#pragma once
#include "playerbot/strategy/Action.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/HealerManaPolicy.h"
#include "playerbot/policy/heal/HealDownrankPolicy.h"
#include "playerbot/strategy/values/CcMarkHoldPolicy.h"
#include "playerbot/strategy/values/PartyMemberWithoutAuraValue.h"
#include "host/TbUnitFacts.h"

namespace ai
{
    // The cast's reach test, shared with the reach prerequisite it generates, so the two can never disagree about the
    // same spell. The reach used to compare the exact centre distance with Spell::CalcMinMaxRange, which is one body
    // radius stricter than this edge-to-edge test: a point-blank spell (RangeEntry SPELL_RANGE_IDX_COMBAT) was ready to
    // cast while its prerequisite still "needed" to move. The prerequisite is pushed above its own cast, so it won every
    // tick and the cast behind it never ran (2026-12-03: a priest stood on three attackers for 39 minutes, full mana).
    // range is the spell's max range (PlayerbotAI::GetSpellRange: the caster's combat reach for the combat index).
    inline bool SpellInCastReach(PlayerbotAI* ai, Player* bot, Unit* target, std::string const& spellName, float range,
        SpellInfo const* info)
    {
        if (!ai || !bot || !target || target == bot)
            return true;
        if (range == ATTACK_DISTANCE)
            return bot->IsWithinMeleeRange(target);
        if (!info)
            return false;

        float const distance = tbhost::Distance(bot, target,
            ai->IsRanged(bot) ? SizeFactor::CombatReach : SizeFactor::CombatReachWithMelee);

        bool canReach = distance <= (range + sPlayerbotAIConfig.contactDistance);
        uint32 const rangeIdx = info->RangeEntry ? info->RangeEntry->ID : 1;
        if (rangeIdx != SPELL_RANGE_IDX_COMBAT && rangeIdx != SPELL_RANGE_IDX_SELF_ONLY && rangeIdx != SPELL_RANGE_IDX_ANYWHERE)
        {
            float maxRange, minRange;
            if (ai->GetSpellRange(spellName, &maxRange, &minRange))
                canReach = distance < maxRange && distance >= minRange;
        }
        return canReach;
    }

    // Issue #T7: several buffers in one party picked the same target in the same
    // tick - a freshly hired member has no auras yet, so every buffer decided
    // "it lacks my buff" before the first cast (1.5 s) had landed the aura, and
    // all of them cast the same spell. This tiny registry is shared by every bot
    // in the process: the caster claims the target (or the whole group for the
    // area buffs) right before casting and the other casters stand down while a
    // claim is live. Claims are time-bounded only - a caster that dies, leaves
    // or logs out is harmless, its entry simply expires.
    class BuffClaimRegistry
    {
    public:
        // Claim a scope (a target's guid, or GroupScope()) for spell.
        static void Claim(ObjectGuid const& caster, ObjectGuid const& scope, std::string const& spell);
        // True when a caster other than `caster` holds a live claim on scope.
        static bool IsClaimedByOther(ObjectGuid const& caster, ObjectGuid const& scope, std::string const& spell);
        // Stable group scope for a bot: its group id when grouped (one id for the
        // whole party, so two separate parties never interfere), its own guid
        // when solo.
        static ObjectGuid GroupScope(Player* bot);
        // True when another bot holds a live claim on target, or on the caster's
        // group for this spell (the group scope covers the area buffs).
        static bool IsTargetClaimedByOther(Player* caster, Unit* target, std::string const& spell);
    };

    class CastSpellAction : public Action
    {
    public:
        CastSpellAction(PlayerbotAI* ai, std::string spell);
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_SINGLE; }
        virtual bool Execute(Event& event) override;
        virtual bool isPossible() override;
		virtual bool isUseful() override;

        // Used when this action is executed as a reaction
        bool ShouldReactionInterruptCast() const override { return true; }

        bool HasReachAction() { return !GetReachActionName().empty(); }

        // The spell this action casts, for readers that need the spell rather than the action name (the spell-id value
        // is keyed by spell name).
        const std::string& GetSpellName() const { return spellName; }
        const uint32& GetSpellID() const { return spellId; }

    protected:
        void SetSpellName(const std::string& name, std::string spellIDContextName = "spell id", bool force = false);
        // Downrank swap: point this action at an already-chosen rank id
        // (same spell line) and refresh the cached range. The id is an
        // explicit override: the next Execute casts it instead of
        // re-resolving the top rank from the spell name.
        void SetSpellId(uint32 id);
        // Drop a stale rank override and point back at the resolved rank
        // (action objects live as long as the bot; an override set for one
        // cast must not leak into the next). No-op when no override is set.
        void ClearSpellIdOverride();

        Value<Unit*>* GetTargetValue() override;
        Unit* GetTarget() override;
        virtual std::string GetTargetName() override { return "current target"; }
        virtual std::string GetTargetQualifier() { return ""; }
        virtual std::string GetReachActionName() { return "reach spell"; }

        virtual NextAction** getPrerequisites() override;

    public:
        // Issue #48: marks this action instance as its kit's filler row, the one row the spell-school switch may rewrite. Only
        // the contexts' "<spell> filler" creators call it; a proc, debuff or cooldown row naming the same spell is the plain
        // action and never asks the switch. `mainNukeName` is the spec's main nuke the switch is asked about when the filler
        // casts another spell (the shadow priest's Mind Flay stands in for Mind Blast); empty means the action's own spell.
        CastSpellAction* AsSchoolFiller(std::string const& mainNukeName = std::string())
        {
            schoolFiller = true;
            schoolMainNuke = mainNukeName.empty() ? mainSpellName : mainNukeName;
            return this;
        }
        bool IsSchoolFiller() const { return schoolFiller; }

    protected:
		float range;

    private:
        // Issue #48: the switch owns no row of the rotation. A kit's filler action (and only that action) asks it which spell
        // its own slot casts: the picked fallback while that can be cast now, the kit's own spell otherwise, no cast while its
        // school is immune and nothing can replace it. Every other cast action is answered "keep" without asking.
        bool RefreshSchoolSwitch();

        bool schoolFiller = false;         // set by AsSchoolFiller on the kit's default row only
        std::string schoolMainNuke;        // the spec's main nuke name the filler asks the switch with

        std::string spellName;
        std::string const mainSpellName;   // the kit's own spell: what a filler casts when the switch keeps it, and what it goes back to
        bool schoolSwitchSwapped = false;  // the current name is a fallback this switch put here; a keep restores the kit's
        uint32 spellId;
        // Rank override from SetSpellId (0 = none, cast by spell name).
        // resolvedSpellId is the id SetSpellName resolved, so clearing the
        // override points back at it (spellId itself holds the swap).
        uint32 resolvedSpellId = 0;
        uint32 spellIdOverride = 0;
    };

    class CastPetSpellAction : public CastSpellAction
    {
    public:
        CastPetSpellAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) {}

        virtual bool isPossible() override;

    protected:
        virtual std::string GetTargetName() override { return "current target"; }
        std::string GetReachActionName() override { return ""; }
    };

	//---------------------------------------------------------------------------------------------------------------------
	class CastAuraSpellAction : public CastSpellAction
	{
	public:
		CastAuraSpellAction(PlayerbotAI* ai, std::string spell, bool isOwner = false) : CastSpellAction(ai, spell), isOwner(isOwner) {}
		virtual bool isUseful() override;

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }

    protected:
        bool isOwner;
	};

    //---------------------------------------------------------------------------------------------------------------------
    class CastMeleeSpellAction : public CastSpellAction
    {
    public:
        CastMeleeSpellAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell)
        {
            range = ATTACK_DISTANCE;
        }

    protected:
        virtual std::string GetReachActionName() override { return "reach melee"; }
    };

    //---------------------------------------------------------------------------------------------------------------------
    // The interrupt rows cast at the "interrupt target" pick - any engaged
    // hostile in range casting an interruptible spell. Only rows fired by
    // an interrupt trigger may use these: a shared action would drag
    // non-interrupt rows off the current target.
    class CastInterruptSpellAction : public CastSpellAction
    {
    public:
        CastInterruptSpellAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) {}

        // A successful cast of a listed cast is the rotation's kick: the run's
        // event is written here, once per cast, not on the value's recalcs.
        bool Execute(Event& event) override;

        // Whether this interrupt skips the damage threat back-off with AiPlayerbot.InterruptIgnoresThreat on
        // (ThreatMultiplier, ThreatCapInterruptExempt): a pure interrupt (Kick, Pummel, Shield Bash, Bash, Counterspell,
        // Silence) adds little threat and stopping the cast is the point. A row that is also a real nuke (Earth Shock,
        // Death Coil) overrides this to false and keeps the gate.
        virtual bool IgnoresThreatCap() const { return true; }

    protected:
        virtual std::string GetTargetName() override { return "interrupt target"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName(); }
    };

    class CastMeleeInterruptSpellAction : public CastInterruptSpellAction
    {
    public:
        CastMeleeInterruptSpellAction(PlayerbotAI* ai, std::string spell) : CastInterruptSpellAction(ai, spell)
        {
            range = ATTACK_DISTANCE;
        }

    protected:
        virtual std::string GetReachActionName() override { return "reach melee"; }
    };

    //---------------------------------------------------------------------------------------------------------------------
    class CastMeleeAoeSpellAction : public CastSpellAction
    {
    public:
        CastMeleeAoeSpellAction(PlayerbotAI* ai, std::string spell, float radius) : CastSpellAction(ai, spell), radius(radius)
        {
            range = ATTACK_DISTANCE;
        }

        virtual bool isUseful() override;

    protected:
        virtual std::string GetReachActionName() override { return ""; }

    protected:
        float radius;
    };

    //---------------------------------------------------------------------------------------------------------------------
    class CastMeleeDebuffSpellAction : public CastAuraSpellAction
    {
    public:
        CastMeleeDebuffSpellAction(PlayerbotAI* ai, std::string spell, bool isOwner = true) : CastAuraSpellAction(ai, spell, isOwner)
        {
            range = ATTACK_DISTANCE;
        }

        virtual bool isUseful() override;

    protected:
        virtual std::string GetReachActionName() override { return "reach melee"; }
    };

    class CastRangedDebuffSpellAction : public CastAuraSpellAction
    {
    public:
        CastRangedDebuffSpellAction(PlayerbotAI* ai, std::string spell, bool isOwner = true) : CastAuraSpellAction(ai, spell, isOwner) {}

        virtual bool isUseful() override;

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }
    };

    class CastMeleeDebuffSpellOnAttackerAction : public CastAuraSpellAction
    {
    public:
        CastMeleeDebuffSpellOnAttackerAction(PlayerbotAI* ai, std::string spell, bool isOwner = true) : CastAuraSpellAction(ai, spell, isOwner)
        {
            range = ATTACK_DISTANCE;
        }

    protected:
        std::string GetReachActionName() override { return "reach melee"; }
        std::string GetTargetName() override { return "attacker without aura"; }
        std::string GetTargetQualifier() override { return GetSpellName(); }
        virtual std::string getName() override { return GetSpellName() + " on attacker"; }
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_AOE; }
    };

    class CastRangedDebuffSpellOnAttackerAction : public CastAuraSpellAction
    {
    public:
        CastRangedDebuffSpellOnAttackerAction(PlayerbotAI* ai, std::string spell, bool isOwner = true) : CastAuraSpellAction(ai, spell, isOwner) {}

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }
        virtual std::string GetTargetName() override { return "attacker without aura"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName(); }
        virtual std::string getName() override { return GetSpellName() + " on attacker"; }
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_AOE; }
    };

	class CastBuffSpellAction : public CastAuraSpellAction
	{
	public:
		CastBuffSpellAction(PlayerbotAI* ai, std::string spell) : CastAuraSpellAction(ai, spell) { }
        virtual std::string GetTargetName() override { return "self target"; }
        virtual bool isUseful() override;
        virtual bool Execute(Event& event) override;
        // Self-cast buffs (death wish, bloodrage, shouts, racials) are not
        // threat events: vetoing them at high threat starved every cooldown
        // whose trigger fires through the fight (Patchwerk 2026-10-14: death
        // wish x0, recklessness x0, blood fury x0 across 77 s at high threat).
        // Donor parity: donor CastBuffSpellAction carries threat type None.
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_NONE; }

    protected:
        // Issue #378: retry window for one attempt on one target, out of combat.
        // The party group buffs widen it (see GreaterBuffOnPartyAction): a single
        // cast covers the whole (sub)group and spends a reagent, so a target that
        // cannot receive the area buff must not burn another reagent every 3 s.
        virtual uint32 GetBuffRetryCooldown() const;

        // Issue #T7: the scopes this cast claims before it is attempted, so other
        // bots stop duplicating it. Default: the resolved target. The greater
        // (area) buffs override it to claim the caster's whole group, under both
        // the greater and the lower single-target name.
        virtual void ClaimBuffCast(Unit* target);

        // Issue #378: out of combat an upkeep buff is not worth its mana while the
        // bot is below its floor. Combat casts (seals, totems, shields, charge
        // re-applies) are never gated. Percentage-cost spells and shapeshift forms
        // are handled inside; see the .cpp for the exemptions.
        bool HasManaForBuff();

        // Issue #359: an upkeep buff has no retry cooldown of its own. Its trigger
        // re-evaluates every tick (BuffTrigger interval < 2) and the engine's
        // failure backoff deliberately exempts bots with a real player master, so a
        // buff whose aura is still missing after the attempt (drink in progress, out
        // of range or LOS, not enough mana, master moving away) was re-attempted on
        // every AI tick - the hired priest "buffs itself, drinks and repeats" loop.
        // One attempt per target per GetBuffRetryCooldown() seconds, out of combat
        // only; the aura gate in CastAuraSpellAction::isUseful still decides whether
        // the buff is needed at all.
        ObjectGuid lastAttemptTarget;
        time_t lastAttemptTime = 0;

        // bot_events.csv telemetry ("SelfBuff"), rate limited: one row per applied
        // self buff, so a recast loop stays countable without flooding the log.
        time_t lastSelfBuffEventTime = 0;
	};

    class CastSpellTargetAction : public CastSpellAction
    {
    public:
        CastSpellTargetAction(PlayerbotAI* ai, std::string spell, std::string targetsValue, bool aliveCheck = false, bool auraCheck = false) : CastSpellAction(ai, spell), targetsValue(targetsValue), aliveCheck(aliveCheck), auraCheck(auraCheck) {}
        virtual std::string GetTargetName() override { return "self target"; }
        virtual bool IsTargetValid(Unit* target);
        Unit* GetTarget() override;

    private:
        std::string targetsValue;
        bool aliveCheck;
        bool auraCheck;
    };

    class CastItemTargetAction : public CastSpellTargetAction
    {
    public:
        CastItemTargetAction(PlayerbotAI* ai, std::string targetsValue, bool aliveCheck = false, bool auraCheck = false) : CastSpellTargetAction(ai, "item target", targetsValue, aliveCheck, false), itemAuraCheck(auraCheck) {}
        virtual bool IsTargetValid(Unit* target) override;
        virtual uint32 GetItemId() = 0;

    protected:
        virtual bool isUseful() override;
        virtual bool isPossible() override;
        virtual bool Execute(Event& event) override;

    private:
        bool HasItemSpellCooldown(uint32 itemId);

    private:
        bool itemAuraCheck;
    };

	class CastEnchantItemAction : public CastSpellAction
	{
	public:
	    CastEnchantItemAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) { }
        virtual std::string GetTargetName() override { return "self target"; }
        virtual bool isPossible() override;
	};

    //---------------------------------------------------------------------------------------------------------------------

    class CastHealingSpellAction : public CastAuraSpellAction
    {
    public:
        CastHealingSpellAction(PlayerbotAI* ai, std::string spell, uint8 estAmount, HealManaEfficiency efficiency) : CastAuraSpellAction(ai, spell, true), estAmount(estAmount), manaEfficiency(efficiency) {}
        CastHealingSpellAction(PlayerbotAI* ai, std::string spell) : CastAuraSpellAction(ai, spell, true), estAmount(15), manaEfficiency(HealManaEfficiency::MEDIUM) {}

    protected:
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_AOE; }
        virtual std::string GetTargetName() override { return "self target"; }
        virtual std::string GetReachActionName() override { return "reach party member to heal"; }

    protected:
        uint8 estAmount;
        HealManaEfficiency manaEfficiency;
    };

    class CastAoeHealSpellAction : public CastHealingSpellAction
    {
    public:
	CastAoeHealSpellAction(PlayerbotAI* ai, std::string spell, uint8 estAmount, HealManaEfficiency efficiency) : CastHealingSpellAction(ai, spell, estAmount, efficiency) {}
	CastAoeHealSpellAction(PlayerbotAI* ai, std::string spell) : CastHealingSpellAction(ai, spell) {}
		virtual std::string GetTargetName() override { return "party member to heal"; }
        virtual bool isUseful() override;
    };

	class CastCureSpellAction : public CastSpellAction
	{
	public:
		CastCureSpellAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) {}
		virtual std::string GetTargetName() override { return "self target"; }
	};

	class PartyMemberActionNameSupport
    {
	public:
		PartyMemberActionNameSupport(std::string spell) : name(spell + " on party") {}
		std::string getName() { return name; }

	private:
		std::string name;
	};

    class HealPartyMemberAction : public CastHealingSpellAction, public PartyMemberActionNameSupport
    {
    public:
        HealPartyMemberAction(PlayerbotAI* ai, std::string spell, uint8 estAmount, HealManaEfficiency efficiency) : CastHealingSpellAction(ai, spell, estAmount, efficiency), PartyMemberActionNameSupport(spell) {}
        HealPartyMemberAction(PlayerbotAI* ai, std::string spell) : CastHealingSpellAction(ai, spell), PartyMemberActionNameSupport(spell) {}
        virtual std::string getName() override { return PartyMemberActionNameSupport::getName(); }
        virtual std::string GetTargetName() override { return "party member to heal"; }
        // Party heals never back off for threat: the threat value reads 100
        // for any mob the tank has not touched yet, so while the tank is
        // busy elsewhere the veto holds every heal and the healer watches
        // the party die at full mana. The back-off is for damage that pulls
        // a mob off the tank, not for keeping its victim alive.
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_NONE; }
        virtual bool isUseful() override;
        // Downrank: at cast start, swap the top-rank spell id for the
        // cheapest known rank covering the wound (missing minus incoming).
        virtual bool Execute(Event& event) override;
    protected:
        // Cheapest known rank covering the target's wound, the top rank on
        // emergency, 0 when this line must not downrank (HoT/shield/hybrid,
        // AoE, cooldown, one rank known, no wound left). Pure scan, no state.
        // Protected so the self-target direct-heal lines (same wound logic,
        // different target) can share it without the party name/target.
        uint32 DownrankSpellId(Unit* target);
    };
    class HealHotPartyMemberAction : public HealPartyMemberAction
    {
    public:
        HealHotPartyMemberAction(PlayerbotAI* ai, std::string spell, uint8 estAmount, HealManaEfficiency efficiency) : HealPartyMemberAction(ai, spell, estAmount, efficiency) {}
        HealHotPartyMemberAction(PlayerbotAI* ai, std::string spell) : HealPartyMemberAction(ai, spell) {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    // Self-target direct heals sharing the party downrank and start-gate logic.
    class CastSelfHealAction : public HealPartyMemberAction
    {
    public:
        CastSelfHealAction(PlayerbotAI* ai, std::string const& spell, uint8 estAmount, HealManaEfficiency efficiency)
            : HealPartyMemberAction(ai, spell, estAmount, efficiency), selfSpell(spell) {}
        std::string getName() override { return selfSpell; }
        std::string GetTargetName() override { return "self target"; }

    private:
        std::string selfSpell;
    };

	class ResurrectPartyMemberAction : public CastSpellAction
	{
	public:
		ResurrectPartyMemberAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) {}

    protected:
        virtual std::string GetTargetName() override { return "party member to resurrect"; }
        virtual std::string GetReachActionName() override { return "reach party member to resurrect"; }
	};
    //---------------------------------------------------------------------------------------------------------------------

    class CurePartyMemberAction : public CastSpellAction, public PartyMemberActionNameSupport
    {
    public:
        CurePartyMemberAction(PlayerbotAI* ai, std::string spell, uint32 dispelType) : CastSpellAction(ai, spell), PartyMemberActionNameSupport(spell), dispelType(dispelType) {}

        // The dispel type this cure removes (a dispel_priority row ranks auras of the same type).
        uint32 GetDispelType() const { return dispelType; }

    protected:
        virtual std::string GetReachActionName() override { return "reach party member to heal"; }
        virtual std::string getName() override { return PartyMemberActionNameSupport::getName(); }
        virtual std::string GetTargetName() override { return "party member to dispel"; }
        virtual std::string GetTargetQualifier() override { return std::to_string(dispelType); }
        // #1296: a tank in a fight leaves the others' cleanses to the healer while one lives (Aku'mai: the paladin
        // tank spent 11 turns on Purify Poison and lost the boss to the leader for 4 s). Itself and a healer still get it.
        virtual bool isUseful() override;

    protected:
        uint32 dispelType;
    };

    //---------------------------------------------------------------------------------------------------------------------

    class BuffOnPartyAction : public CastBuffSpellAction, public PartyMemberActionNameSupport
    {
    public:
        BuffOnPartyAction(PlayerbotAI* ai, std::string spell, bool ignoreTanks = false) : CastBuffSpellAction(ai, spell), PartyMemberActionNameSupport(spell), ignoreTanks(ignoreTanks) {}
        // Issue #468 (donor UpgradeToGroupIfAppropriate): when this single has
        // a group variant and the group cast is ready (trained, stocked, and
        // enough members lack both auras), stand the single down so the group
        // version fires instead of N single casts. Runs beneath the aura,
        // claim, retry and mana gates in CastBuffSpellAction::isUseful.
        virtual bool isUseful() override;

    protected:
        virtual std::string getName() override { return PartyMemberActionNameSupport::getName(); }
        virtual std::string GetTargetName() override { return "party member without aura"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName() + "-" + (ignoreTanks ? "1" : "0"); }
        // Counts live same-map group members lacking both this buff (or its
        // window-expiring aura) and its group variant. Shared with the quorum
        // gate below; per tick, bounded by group size, no DB or world scan.
        uint32 CountGroupMembersMissingBoth(std::string const& groupName) const;

    protected:
        bool ignoreTanks;
    };

    //---------------------------------------------------------------------------------------------------------------------

    class GreaterBuffOnPartyAction : public CastBuffSpellAction, public PartyMemberActionNameSupport
    {
    public:
        GreaterBuffOnPartyAction(PlayerbotAI* ai, std::string spell, bool ignoreTanks = false, std::string lowerSpell = "") : CastBuffSpellAction(ai, spell), PartyMemberActionNameSupport(spell), ignoreTanks(ignoreTanks), lowerSpell(lowerSpell) {}

    protected:
        virtual std::string getName() override { return PartyMemberActionNameSupport::getName(); }
        virtual std::string GetTargetName() override { return "party member without aura"; }
        // Greater buffs get the long retry window: the cast is area-wide and costs
        // a reagent, so a member the area never covers is only re-attempted once a
        // minute. While it is cooling down isUseful() is false and the engine runs
        // the lower-priority single-target buff for that member instead.
        virtual uint32 GetBuffRetryCooldown() const override;
        // Issue #T7: a greater buff covers the whole (sub)group from one cast, so
        // the claim is on the group (under the greater and the lower spell name)
        // and every other bot stands down for both casts.
        virtual void ClaimBuffCast(Unit* target) override;
        // Must match GreaterBuffOnPartyTrigger::GetTargetValue(): the member has
        // to lack the lower single-target buff as well (issue #378).
        virtual std::string GetTargetQualifier() override { return PartyMemberAuraQualifier(GetSpellName() + (lowerSpell.empty() ? "" : "," + lowerSpell), ignoreTanks, true); }

    private:
        bool ignoreTanks;
        std::string lowerSpell;
    };

    //---------------------------------------------------------------------------------------------------------------------

    class PartyTankActionNameSupport
    {
    public:
        PartyTankActionNameSupport(std::string spell) : name(spell + " on tank") {}
        std::string getName() { return name; }

    private:
        std::string name;
    };

    class BuffOnTankAction : public CastBuffSpellAction, public PartyMemberActionNameSupport
    {
    public:
        BuffOnTankAction(PlayerbotAI* ai, std::string spell) : CastBuffSpellAction(ai, spell), PartyMemberActionNameSupport(spell) {}

    protected:
        virtual std::string getName() override { return PartyMemberActionNameSupport::getName(); }
        virtual std::string GetTargetName() override { return "party tank without aura"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName(); }
    };

    class CastShootAction : public CastSpellAction
    {
    public:
        CastShootAction(PlayerbotAI* ai) : CastSpellAction(ai, "shoot"), rangedWeapon(nullptr), weaponDelay(0), needsAmmo(false) {}
        ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_NONE; }
        bool Execute(Event& event) override;
        bool isPossible() override;
        bool isUseful() override;

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }

    private:
        void UpdateWeaponInfo();

    private:
        const Item* rangedWeapon;
        uint32 weaponDelay;
        bool needsAmmo;
    };
    // The airborne-boss wand row (OnyxiaFightStrategy): "shoot", unless AirborneWandYields.
    class CastAirborneShootAction : public CastShootAction
    {
    public:
        CastAirborneShootAction(PlayerbotAI* ai) : CastShootAction(ai) {}
        bool isUseful() override;
    };

    // Stops a running wand so the next tick can cast (see WandPolicy.h).
    // The GCD of the last wand shot runs until the next shot would fire, so
    // the bot waits that long instead of re-picking "shoot" on the way.
    // Used by the mage, priest and warlock "wand blocks ..." rows.
    class StopWandAction : public Action
    {
    public:
        StopWandAction(PlayerbotAI* ai) : Action(ai, "stop wand") {}

        bool isUseful() override;
        bool Execute(Event& event) override;
    };

    class RemoveBuffAction : public Action
    {
    public:
        RemoveBuffAction(PlayerbotAI* ai, std::string spell) : Action(ai, "remove aura"), name(spell) {}
        virtual std::string getName() override { return "remove " + name; }
        virtual bool isUseful() override;
        virtual bool Execute(Event& event) override;
        virtual bool isUsefulWhenStunned() override { return true; }
    private:
        std::string name;
    };

    // racials

    // heal
    HEAL_ACTION(CastCannibalizeAction, "cannibalize");

    // buff

    BUFF_ACTION(CastShadowmeldAction, "shadowmeld");
    BUFF_ACTION(CastBerserkingAction, "berserking");
    BUFF_ACTION(CastBloodFuryAction, "blood fury");
    BUFF_ACTION(CastStoneformAction, "stoneform");
    BUFF_ACTION(CastPerceptionAction, "perception");

    // spells


    // War Stomp is a self-centred 8-yd AoE stun (20549, range self, radius
    // index 14). Cast it only where the bot stands: no reach prerequisite
    // (the engine runs a prerequisite before isPossible, so a reach on a
    // cooling-down Stomp walked casters and hunters into melee every tick),
    // the current target must already be inside the radius, and the spell
    // must be off cooldown. Donor 79bd428 casts it as a melee-range spell.
    class CastWarStompAction : public CastMeleeAoeSpellAction
    {
    public:
        CastWarStompAction(PlayerbotAI* ai) : CastMeleeAoeSpellAction(ai, "war stomp", 8.0f)
        {
            range = radius;
        }

        bool isUseful() override
        {
            return GetSpellID() && sServerFacade.IsSpellReady(bot, GetSpellID()) && CastMeleeAoeSpellAction::isUseful();
        }
    };
    class CastManaTapAction : public CastSpellAction
    {
    public:
        CastManaTapAction(PlayerbotAI* ai) : CastSpellAction(ai, "mana tap") {}
    };

    class CastArcaneTorrentAction : public CastSpellAction
    {
    public:
        CastArcaneTorrentAction(PlayerbotAI* ai) : CastSpellAction(ai, "arcane torrent") {}
    };

    //cc breakers

    BUFF_ACTION(CastWillOfTheForsakenAction, "will of the forsaken");
    BUFF_ACTION_U(CastEscapeArtistAction, "escape artist", !ai->HasAura("stealth", AI_VALUE(Unit*, "self target")));


    class CastSpellOnEnemyHealerAction : public CastSpellAction
    {
    public:
        CastSpellOnEnemyHealerAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) {}

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }
        virtual std::string GetTargetName() override { return "enemy healer target"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName(); }
        virtual std::string getName() override { return GetSpellName() + " on enemy healer"; }
    };

    class CastSnareSpellAction : public CastRangedDebuffSpellAction
    {
    public:
        CastSnareSpellAction(PlayerbotAI* ai, std::string spell) : CastRangedDebuffSpellAction(ai, spell) {}

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }
        virtual std::string GetTargetName() override { return "snare target"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName(); }
        virtual std::string getName() override { return GetSpellName() + " on snare target"; }
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_NONE; }
    };

    class CastCrowdControlSpellAction : public CastRangedDebuffSpellAction
    {
    public:
        CastCrowdControlSpellAction(PlayerbotAI* ai, std::string spell) : CastRangedDebuffSpellAction(ai, spell) {}
        bool IsCrowdControlAction() const override { return true; }
        std::string GetCrowdControlSpellName() const override { return GetSpellName(); }

        // The chooser keeps an assigned mark as "cc target" at any range
        // (so the reach can run); the cast itself starts only in line of
        // sight and CcCastRangeMargin inside the spell's range, so a mark
        // that moves during the cast bar does not leave range or sight and
        // fail the cast when it finishes. "reach cc" closes to that distance.
        bool isPossible() override
        {
            if (!CastRangedDebuffSpellAction::isPossible())
                return false;
            Unit* target = GetTarget();
            if (!target || target == bot)
                return true;
            // The spell's own max range, not the action's `range` field: a
            // subclass may narrow that for targeting while the cast gate
            // must match "reach cc", which qualifies on the spell range.
            float spellRange;
            if (!ai->GetSpellRange(GetSpellName(), &spellRange))
                return true;
            return CcCastInReach(bot->GetDistance(target), spellRange, (bot)->IsWithinLOSInMap(target, true ? LINEOFSIGHT_ALL_CHECKS : LINEOFSIGHT_CHECK_VMAP));
        }

    private:
        virtual std::string GetReachActionName() override { return "reach cc"; }
        virtual std::string GetTargetName() override { return "cc target"; }
        virtual std::string GetTargetQualifier() override { return GetSpellName(); }
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_NONE; }
    };

    class CastProtectSpellAction : public CastSpellAction
    {
    public:
        CastProtectSpellAction(PlayerbotAI* ai, std::string spell) : CastSpellAction(ai, spell) {}
        virtual bool isUseful() override { return CastSpellAction::isUseful() && !ai->HasAura(GetSpellName(), GetTarget()); }

    protected:
        virtual std::string GetReachActionName() override { return "reach spell"; }
        virtual std::string GetTargetName() override { return "party member to protect"; }
        virtual ActionThreatType getThreatType() override { return ActionThreatType::ACTION_THREAT_NONE; }
    };

    class InterruptCurrentSpellAction : public Action
    {
    public:
        InterruptCurrentSpellAction(PlayerbotAI* ai) : Action(ai, "interrupt current spell") {}
        virtual bool isUseful() override;
        virtual bool Execute(Event& event) override;
    };

}
