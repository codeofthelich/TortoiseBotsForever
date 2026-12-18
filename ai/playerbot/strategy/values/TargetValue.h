#pragma once
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/ChatHelper.h"
#include "playerbot/strategy//AiObject.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/policy/combat/RunnerFinishPolicy.h"
#include <map>

namespace ai
{
    class FindTargetStrategy
    {
    public:
        FindTargetStrategy(PlayerbotAI* ai)
        {
            result = NULL;
            this->ai = ai;
        }

    public:
        Unit* GetResult() { return result; }

    public:
        virtual void CheckAttacker(Unit* attacker, ThreatManager* threatManager) = 0;
        void GetPlayerCount(Unit* creature, int* tankCount, int* dpsCount);

    protected:
        Unit* result;
        PlayerbotAI* ai;

    protected:
        std::map<Unit*, int> tankCountCache;
        std::map<Unit*, int> dpsCountCache;
    };

    class FindNonCcTargetStrategy : public FindTargetStrategy
    {
    public:
        FindNonCcTargetStrategy(PlayerbotAI* ai) : FindTargetStrategy(ai) {}

        // True when every live enemy fighting the group is a CC mark (Moon
        // or a bot's assigned "rti cc" mark), not counting `except`. Judged
        // from the raw "attackers" list, so a stunned, rooted, feared or
        // sheeped unmarked mob still counts as an enemy left to fight.
        // False when no live enemy is in the list at all; a live `except`
        // counts as one (CcOnlyMarksLeft in CcMarkHoldPolicy.h).
        bool OnlyCcMarksLeft(Unit* except = nullptr);

        // The unit is crowd-controlled right now: a damage-breakable CC
        // (sheep, sap, gouge, shackle, hibernate, trap, seduction, ...), a
        // fear or a banish. Frost Nova's root is not crowd control here.
        static bool IsCrowdControlled(PlayerbotAI* ai, Unit* unit);
        // A unit damage dealers must leave: damage-breakable CC, fear, banish,
        // roots or a stun, unless a skull mark orders it killed. The helper
        // also reads HasBreakableCC so sleep, repentance and the other
        // breakable auras stay covered.
        static bool IsCrowdControlledForDamage(PlayerbotAI* ai, Unit* unit);
        // True when `unit` is crowd-controlled and another uncontrolled
        // attacker remains: leave it and take the next target. When every
        // remaining enemy is held the pick falls back to it so the fight ends.
        static bool SkipsCrowdControlledTarget(PlayerbotAI* ai, Unit* unit);
        // `caster`'s cast bar is a crowd-control spell aimed at `target`.
        static bool IsCastingCcAt(Unit* caster, Unit* target);
        // The spell carries a crowd-control mechanic (polymorph, banish,
        // fear, sleep, knockout/sap, shackle) on the spell or an effect.
        static bool IsCcSpell(SpellInfo const* info);

    protected:
        // Moon or a bot's assigned "rti cc" mark, crowd-controlled or not.
        bool IsCcMark(Unit* attacker);
        // A CC mark the party leaves alone: a mark that is crowd-controlled,
        // has a group member's CC cast bar on it, is not fighting yet, or is
        // in its hold window (CcMarkHoldPolicy.h, first 10 s of combat) with
        // its CC bot ready and in range. A free mark (CC missed, broke, no
        // CC bot, or the window ran out) is a normal enemy.
        virtual bool IsCcTarget(Unit* attacker);
        bool IsCcProtected(Unit* unit);
        // `player` (a bot with AI `memberAi`) can CC `unit` now: "cc" on,
        // knows a fitting cast-time CC spell off cooldown, within spell
        // range + 5 yd. Whether `unit` is its mark is the caller's test.
        static bool IsCcBotReadyFor(PlayerbotAI* memberAi, Player* player, Unit* unit);

    };

    // Crowd control the party must not break, checked outside a target
    // tournament (current target, snare/DoT picks, splash). Build one per
    // decision: the "only CC marks left" answer is computed once, on need.
    class CcGuard : public FindNonCcTargetStrategy
    {
    public:
        CcGuard(PlayerbotAI* ai) : FindNonCcTargetStrategy(ai), onlyMarksLeft(-1) {}
        void CheckAttacker(Unit* /*attacker*/, ThreatManager* /*threatManager*/) override {}

        // A protected CC mark (see IsCcTarget) while any other enemy still
        // fights the group: nobody targets, taunts, DoTs or splashes it (it
        // is killed last, see TargetValue::FindLastCcTarget).
        bool IsHeldCcMark(Unit* unit);
        // This bot's own assigned CC mark ("rti cc target") that it can CC
        // now (IsCcBotReadyFor), held or free.
        bool IsOwnReadyCcMark(Unit* unit);
        // A group member's cast bar is a CC spell aimed at `unit`.
        bool GroupCastsCcAt(Unit* unit);
        // An enemy fighting the group within `radius` of `center` (bounding
        // radii included) that holds a damage-breakable CC, or with
        // `includeMarks` is a held CC mark (being or about to be CC'd), or
        // is this bot's own ready CC mark while other enemies are left (the
        // CC bot never splashes the mob it will sheep next). The group's
        // crowd-control marks (its CC raid icons) are checked on their own
        // too: a mark that is not fighting yet is in no attackers list, and a
        // crowd-control order clears this bot's own `rti cc`, so only the
        // icons still name it. A mark the burst cannot hit (a Moon on an ally)
        // never counts, and an untouched mark stays held while other marks are
        // finished (CcMarkBlocksArea). Whether the burst can hit a mark is the
        // caster's attack validity with `spell` (null when the area is not a
        // spell): the core's enemy-area selector applies the same test, which
        // admits an attackable neutral creature the pack has not engaged yet.
        // A mark also has to stand inside the blast's cylinder: the core bounds
        // the height difference by the radius, so a mark on another floor never
        // holds the burst (CcMarkInAreaCylinder).
        // `skip` (may be null) is not counted (CcGuardCountsUnit): Blade Flurry
        // passes the rogue's own victim, which its proc never hits.
        bool ProtectedEnemyNear(WorldObject* center, float radius, bool includeMarks, Unit* skip = nullptr,
            SpellInfo const* spell = nullptr);
        // A CC mark fighting the group within `radius` of `center` whose CC
        // bot (the group bot with it as "rti cc target") can CC it now
        // (IsCcBotReadyFor), at any combat time, while other enemies are
        // left. Only Blade Flurry's cancel uses it (CcCancelBladeFlurry).
        bool ReadyCcMarkNear(WorldObject* center, float radius);
        // A periodic damage aura from the group is on `unit`: a member's, a
        // player's or the pet of one. Its ticks break a crowd control the
        // moment it lands, so the run's automatic crowd control never marks
        // such a unit and its CC bot never casts on it (an enemy's aura is no
        // reason to skip it).
        bool PartyDotOn(Unit* unit);
        // The two halves of the DoT rule (CcDotTargetAllowed): a CC mark (the
        // group's Moon, a member's "rti cc", a bot's "rti cc target"), and
        // crowd control right now.
        bool IsCcMarkedUnit(Unit* unit);
        bool IsCrowdControlledUnit(Unit* unit);
        // A unit under the group's damage-breakable crowd control stands inside
        // the area of the running channel or ground effect `spell`: it is
        // cancelled (the spell's cast-start guard only saw the area before the
        // sheep landed). The area's centre and radius come from the spell data.
        bool CcInRunningArea(Spell const* spell);
        // The verdict every enemy-area guard returns for a blast centred on
        // `center` with `radius`: a `.tb ignore` mob near it, an enemy under
        // damage-breakable CC in it (the "possible targets no los" list, where
        // a sheeped or sapped mob sits), or a protected enemy in it (a held CC
        // mark, or this bot's own mark it will CC next). The spell-data guard
        // and actions whose burst the data does not describe both read it, so
        // they cannot disagree about what a blast may touch. `spell` is the
        // area spell whose blast is judged (null when it is not one): it feeds
        // the marked-unit hit test, so a neutral mark the spell can hit counts.
        bool AreaSpellBlocked(WorldObject* center, float radius, SpellInfo const* spell = nullptr);
        // The breakable-CC half alone, forced to a spot and radius.
        bool BreakableCcNear(WorldObject* center, float radius);
        // A `.tb ignore` mob near the spell: within the ignore radius of this
        // bot, or within the blast plus that radius of the blast's centre.
        bool IgnoredMobNear(WorldObject* blastCenter, float blastRadius);

    private:
        // "possible targets no los" around one point: the list a
        // crowd-controlled unit stays in while it attacks nobody.
        bool BreakableCcNear(float x, float y, float z, uint32 mapId, float radius);
        bool OnlyMarksLeftCached();
        int onlyMarksLeft;
    };

    class TargetValue : public UnitCalculatedValue
	{
	public:
        TargetValue(PlayerbotAI* ai, std::string name = "target", int checkInterval = 1) : UnitCalculatedValue(ai, name, checkInterval) {}
#ifdef GenerateBotHelp
        virtual std::string GetHelpName() { return "target"; } //Must equal iternal name
        virtual std::string GetHelpTypeName() { return "target"; }
        virtual std::string GetHelpDescription() { return "This value contains a [h:object|unit] which is the best target based on the current target strategy."; }
        virtual std::vector<std::string> GetUsedValues() { return { "possible attack targets" }; }
#endif
    protected:
        Unit* FindTarget(FindTargetStrategy* strategy);
        // A human attack command stores its target separately from the
        // transient current/dps/tank values.  Target selectors use this helper
        // to preserve that commitment while the normal combat engine catches
        // up and creates threat.
        Unit* GetExplicitAttackTarget();
        // Kill-last fallback for the tank/DPS pickers: once only CC-marked
        // mobs (Moon or a bot's assigned "rti cc" mark) are left fighting the
        // group, sheeped or free, the first live one in combat is the target
        // instead of none. Any other enemy, crowd-controlled or not, blocks it.
        Unit* FindLastCcTarget();
    };

    class RpgTargetValue : public ManualSetValue<GuidPosition>
    {
    public:
        RpgTargetValue(PlayerbotAI* ai, std::string name = "rpg target") : ManualSetValue<GuidPosition>(ai, GuidPosition(), name) {}
#ifdef GenerateBotHelp
        virtual std::string GetHelpName() { return "rpg target"; } //Must equal iternal name
        virtual std::string GetHelpTypeName() { return "rpg"; }
        virtual std::string GetHelpDescription() { return "This value contains the [h:object|objectGuid] of a [h:object|unit] or [h:object|gameObject] to move to and rpg with.\nThis value is manually set."; }
        virtual std::vector<std::string> GetUsedValues() { return {}; }
#endif

        virtual std::string Format() override
        {
            return chat->formatGuidPosition(value, bot);
        }
    };

    class TravelTargetValue : public ManualSetValue<TravelTarget*>
    {
    public:
        TravelTargetValue(PlayerbotAI* ai, std::string name = "travel target") : ManualSetValue<TravelTarget*>(ai, new TravelTarget(ai), name) {}
        virtual ~TravelTargetValue() override { delete value; }
    };

    class LeaderTravelTargetValue : public CalculatedValue<TravelTarget*>
    {
    public:
        LeaderTravelTargetValue(PlayerbotAI* ai, std::string name = "leader travel target") : CalculatedValue<TravelTarget*>(ai, name) {};

        virtual TravelTarget* Calculate() override;
    };

    class IgnoreRpgTargetValue : public ManualSetValue<std::set<ObjectGuid>& >
    {
    public:
        IgnoreRpgTargetValue(PlayerbotAI* ai) : ManualSetValue<std::set<ObjectGuid>& >(ai, data, "ignore rpg targets") {}

    private:
        std::set<ObjectGuid> data;
    };

    // Targets a reach action gave up on - out of line of sight with no headway towards
    // them (see ReachTargetAction) - mapped to the time (ms) until which they are left
    // alone. Honoured by AttackersValue::IgnoreTarget, so neither the current target nor
    // the next grind pick lands on them again right away.
    class UnreachableTargetsValue : public ManualSetValue<std::map<ObjectGuid, uint32>& >
    {
    public:
        UnreachableTargetsValue(PlayerbotAI* ai) : ManualSetValue<std::map<ObjectGuid, uint32>& >(ai, data, "unreachable targets") {}

    private:
        std::map<ObjectGuid, uint32> data;
    };

    // Targets a melee chase set aside because they stand in a creature aura keep-out
    // (MovementAction::HoldChaseOutsideKeepout), mapped to the time (ms) until which they
    // are refused. A book of its own, apart from "unreachable targets", so the pick paths
    // that bypass the attackers list (the group tank's victim, raid marks) refuse exactly
    // these and nothing a reach or combat-stuck give-up wrote. Read through
    // AttackersValue::IsKeepoutSetAside; an explicit attack order erases the entry
    // (CommitExplicitAttackTarget).
    class KeepoutSetAsideValue : public ManualSetValue<std::map<ObjectGuid, uint32>& >
    {
    public:
        KeepoutSetAsideValue(PlayerbotAI* ai) : ManualSetValue<std::map<ObjectGuid, uint32>& >(ai, data, "keepout set aside") {}

    private:
        std::map<ObjectGuid, uint32> data;
    };

    // Runners a bot of a dungeon run let go at a ledge, and its last navmesh
    // read of the way to each (AttackersValue::RunnerLetGoAtLedge,
    // RunnerFinishPolicy RunnerLedgeEntry): purged on every access and capped
    // (PurgeRunnerBook). A book of its own, apart from "unreachable targets":
    // that one is lifted when the mob hits the bot in sight, which a mob below
    // the ledge can do. An explicit attack order erases the entry
    // (CommitExplicitAttackTarget).
    class RunnersLetGoValue : public ManualSetValue<std::map<ObjectGuid, RunnerLedgeEntry>& >
    {
    public:
        RunnersLetGoValue(PlayerbotAI* ai) : ManualSetValue<std::map<ObjectGuid, RunnerLedgeEntry>& >(ai, data, "runners let go") {}

    private:
        std::map<ObjectGuid, RunnerLedgeEntry> data;
    };

    // The kinds (creature entries) a reach action gave up on, mapped to the time (ms) until
    // which the bot leaves that kind alone. A spot full of the same creatures - a mine full
    // of kobolds - was otherwise given up on one creature at a time (measured: one bot gave
    // up on Kobold Worker 72 times in an hour and never left the hill). Honoured by
    // AttackersValue::IgnoreTarget and by GrindTravelDestination::IsActive, so the grind
    // destination for that kind drops too and the bot moves on.
    class UnreachableEntriesValue : public ManualSetValue<std::map<uint32, uint32>& >
    {
    public:
        UnreachableEntriesValue(PlayerbotAI* ai) : ManualSetValue<std::map<uint32, uint32>& >(ai, data, "unreachable entries") {}

    private:
        std::map<uint32, uint32> data;
    };

    class TalkTargetValue : public ManualSetValue<ObjectGuid>
    {
    public:
        TalkTargetValue(PlayerbotAI* ai, std::string name = "talk target") : ManualSetValue<ObjectGuid>(ai, ObjectGuid(), name) {}
    };

    class AttackTargetValue : public ManualSetValue<ObjectGuid>
    {
    public:
        AttackTargetValue(PlayerbotAI* ai, std::string name = "attack target") : ManualSetValue<ObjectGuid>(ai, ObjectGuid(), name) {}
    };

    class ExplicitAttackTargetValue : public ManualSetValue<ObjectGuid>
    {
    public:
        ExplicitAttackTargetValue(PlayerbotAI* ai, std::string name = "explicit attack target")
            : ManualSetValue<ObjectGuid>(ai, ObjectGuid(), name) {}
    };

    class PullTargetValue : public UnitManualSetValue
    {
    public:
        PullTargetValue(PlayerbotAI* ai, std::string name = "pull target") : UnitManualSetValue(ai, nullptr, name) {}
        void Set(Unit* unit) override;
        Unit* Get() override;

    private:
        ObjectGuid guid;
    };

    class FollowTargetValue : public UnitCalculatedValue
    {
    public:
        FollowTargetValue(PlayerbotAI* ai, std::string name = "follow target") : UnitCalculatedValue(ai, name) {}
        Unit* Calculate() override;
    };

    class ManualFollowTargetValue : public GuidPositionManualSetValue
    {
    public:
        ManualFollowTargetValue(PlayerbotAI* ai, std::string name = "manual follow target") : GuidPositionManualSetValue(ai, GuidPosition(), name) {}
    };

    class ClosestAttackerTargetingMeTargetValue : public UnitCalculatedValue
    {
    public:
        ClosestAttackerTargetingMeTargetValue(PlayerbotAI* ai, std::string name = "closest attacker targeting me") : UnitCalculatedValue(ai, name) {}
        Unit* Calculate() override;
    };

    class FriendlyManualTargetsValue : public ManualSetValue<std::list<ObjectGuid>>
    {
    public:
        FriendlyManualTargetsValue(PlayerbotAI* ai) : ManualSetValue<std::list<ObjectGuid>>(ai, {}) {}
        std::list<ObjectGuid> Get() override;
        std::list<ObjectGuid> LazyGet() override;
    };

    class FocusHealTargetValue : public FriendlyManualTargetsValue
    {
    public:
        FocusHealTargetValue(PlayerbotAI* ai) : FriendlyManualTargetsValue(ai) {}
    };

    class BoostTargetsValue : public FriendlyManualTargetsValue
    {
    public:
        BoostTargetsValue(PlayerbotAI* ai) : FriendlyManualTargetsValue(ai) {}
    };

    class ReviveTargetsValue : public FriendlyManualTargetsValue
    {
    public:
        ReviveTargetsValue(PlayerbotAI* ai) : FriendlyManualTargetsValue(ai) {}
    };

    class BuffTargetsValue : public FriendlyManualTargetsValue
    {
    public:
        BuffTargetsValue(PlayerbotAI* ai) : FriendlyManualTargetsValue(ai) {}
    };
}

using ai::TargetValue;
