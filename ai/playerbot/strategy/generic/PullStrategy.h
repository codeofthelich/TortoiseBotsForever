#pragma once
#include "playerbot/strategy/Strategy.h"
#include "playerbot/strategy/Multiplier.h"
#include "playerbot/PullOpeningPolicy.h"

namespace ai
{
    class PullStrategy : public Strategy
    {
    public:
        PullStrategy(PlayerbotAI* ai, std::string pullAction, std::string prePullAction = "");

    public:
        std::string getName() override { return "pull"; }

        static PullStrategy* Get(PlayerbotAI* ai);
        static uint8 GetMaxPullTime() { return 15; }
        const time_t& GetPullStartTime() const { return pullStartTime; }

        bool CanDoPullAction(Unit* target);

        Unit* GetTarget() const;
        bool HasTarget() const { return GetTarget() != nullptr; }

        virtual std::string GetPullActionName() const;
        std::string GetSpellName() const;
        float GetRange() const;
        // The range of the ranged opening this bot would fire on a pull that opens from range (a pullback or a
        // `ranged` order), whatever command is active now: its pull spell, or for a "shoot" pull the equipped ranged
        // weapon's shot (bow/gun/crossbow/wand) when GetRangedBlocker passes. Read as GetRange reads it (the spell's
        // max range less CONTACT_DISTANCE). 0 when it has none (no weapon, skill, spell or ammo; a spell it does not
        // know). The run leader's stand pull reads it (Facts::leadShotYd, #942).
        float GetRangedOpeningRange() const;
        // The nearest a target may stand for GetRangedOpeningRange's opener to land: a "shoot" pull's dead zone (the
        // shoot spell's own minimum range, else 8 yd, as GetRangedBlocker's TooClose reads it; inside it GetPullActionName
        // turns the pull into a melee `reach pull`); 0 for a spell pull. The wait's walker pull reads it
        // (Facts::waitWalkerShotMinYd).
        float GetRangedOpeningMinRange() const;

        virtual std::string GetPreActionName() const;

        void RequestPull(Unit* target, bool resetTime = true);
        bool IsPullPendingToStart() const { return pendingToStart; }
        bool HasPullStarted() const { return pullStartTime > 0; }
        // Approach-headway clock (PullReachPolicy.h): NotePullApproach is fed
        // the tank-to-target distance while the pull has not landed; the pull
        // only times out after a full window without headway, or past the
        // total cap, so a progressing cross-room walk keeps its target.
        void NotePullApproach(float distanceNow, bool moving);
        bool HasPullApproachExpired() const;
        bool HasPullActionCompleted() const { return pullActionCompleted; }
        // "reach pull" ran for the current command (it may have launched nothing): the order's
        // start check reads it before it lets an airborne target's launch wait for the next tick.
        bool HasReachPullAttempted() const { return reachPullAttempted; }
        void NoteReachPullAttempted() { reachPullAttempted = true; }
        // Ranged pull: the cast only opens the core's ranged auto-repeat, the
        // arrow flies a swing later (Unit::_UpdateAutoRepeatSpell) and any
        // other cast or movement cancels it. The pull action records the cast
        // here and waits for the target to show the shot before it completes.
        bool HasPullActionCast() const { return pullActionCastMs != 0; }
        uint32 GetPullActionCastAgeMs() const;
        void NotePullActionCast();
        void OnPullStarted();
        void OnPullActionCompleted();
        void OnPullEnded();
        ReactStates GetPetReactState() const { return petReactState; }
        void SetPetReactState(ReactStates reactState) { petReactState = reactState; }
        // Per-command mode: true while a pull/pullback command owns this pull.
        // The return leg follows the intent snapshotted by RequestPull, not the
        // strategy set at evaluation time.
        void BeginCommand(bool pullback, bool hadPullBackStrategy, uint32 joinDelaySeconds = 0, bool rangedOrder = false,
            bool bodyOrder = false);
        bool IsCommandActive() const { return commandActive; }
        bool IsCommandPullback() const { return commandPullback; }
        bool IsCommandRangedOrder() const { return commandRangedOrder; }
        // The order said `body`: walk in whatever the mob does (DecideOpening's
        // automatic far/unreachable rule cannot turn it back into a ranged pull).
        bool IsCommandBodyOrder() const { return commandBodyOrder; }
        // The order said `stand` (PullOrderOption::stationary): the opener fires from where the puller stands, and the pull
        // never moves for it. Set after BeginCommand (which clears it) by the pullback order; ends with the command.
        void SetCommandStationary(bool stationary) { commandStationary = stationary; }
        bool IsCommandStationary() const { return commandActive && commandStationary; }
        // A stationary pull whose shot cannot land from here: the live target is out of the opener's range, or the opener
        // would be a melee `reach pull` (the weapon's dead zone, a blocker), or the bot cannot see it (a pull that has to move to
        // regain the line). The pull actions check this before any movement
        // and cancel the pull (CancelStationaryPull) instead of approaching.
        bool StationaryShotBlocked(Unit* target) const;
        // Ends the pull in place: the armed opener (an auto-repeat shot) is dropped too, so it cannot fire after the pull is gone.
        void CancelStationaryPull();
        // How the commanded pull opens (decided on the first RequestPull):
        // wanted from range or not, and why. What the tank can actually do
        // about it is GetRangedBlocker / GetPullActionName.
        bool CommandWantsRanged() const { return commandWantsRanged; }
        PullOpeningReason GetOpeningReason() const { return openingReason; }
        bool IsTargetPathReachable() const { return pathReachable; }
        // Why the tank cannot fire its ranged weapon at `distance` yards
        // (negative = ignore the minimum range): no weapon, skill, shoot spell,
        // ammo, or the mob is inside the shot's dead zone. Weapon-class pulls
        // ("shoot") only; a spell pull has no weapon to miss.
        PullRangedBlocker GetRangedBlocker(float distance = -1.0f) const;
        bool IsPullBackIntent() const { return pullBackIntent; }
        bool HadPullBack() const { return hadPullBack; }
        // A plain pull command attacks at the pack, even when the tank's kit
        // carries "pull back" for its automatic pulls. The host order layer
        // sets this for the request; RequestPull snapshots it into the intent,
        // so the pull end cannot turn the order into a return.
        void SuppressReturn() { returnSuppressed = true; }
        void ClearReturnSuppression() { returnSuppressed = false; }
        uint32 GetCommandJoinDelay() const { return commandJoinDelay; }
        time_t GetReturnStartTime() const { return returnStartTime; }
        // What BeginCommand changes, so a command refused after it can put an
        // earlier pull's command state back exactly.
        struct CommandState
        {
            bool active;
            bool pullback;
            bool hadPullBack;
            uint32 joinDelay;
            time_t returnStartTime;
            bool rangedOrder;
            bool bodyOrder;
            bool wantsRanged;
            PullOpeningReason reason;
            bool pathReachable;
            bool stationary;
        };
        CommandState SaveCommand() const
        {
            return { commandActive, commandPullback, hadPullBack, commandJoinDelay, returnStartTime,
                commandRangedOrder, commandBodyOrder, commandWantsRanged, openingReason, pathReachable, commandStationary };
        }
        void RestoreCommand(CommandState const& state)
        {
            commandActive = state.active;
            commandPullback = state.pullback;
            hadPullBack = state.hadPullBack;
            commandJoinDelay = state.joinDelay;
            returnStartTime = state.returnStartTime;
            commandRangedOrder = state.rangedOrder;
            commandBodyOrder = state.bodyOrder;
            commandWantsRanged = state.wantsRanged;
            openingReason = state.reason;
            pathReachable = state.pathReachable;
            commandStationary = state.stationary;
        }

    private:
        void SetTarget(Unit* target);
        void DecideOpening(Unit* target);

        void InitCombatTriggers(std::list<TriggerNode*>& triggers) override;
        void InitNonCombatTriggers(std::list<TriggerNode*>& triggers) override;
        void InitDeadTriggers(std::list<TriggerNode*>& triggers) override;
        void InitCombatMultipliers(std::list<Multiplier*>& multipliers) override;
        void InitNonCombatMultipliers(std::list<Multiplier*>& multipliers) override;

    private:
        std::string pullActionName; //shoot
        std::string preActionName;
        bool pendingToStart;
        bool pullActionCompleted;
        bool reachPullAttempted;
        time_t pullStartTime;
        // Approach-headway clock: last time the walk closed in, and the
        // distance of that sample (-1 = none yet). See PullReachPolicy.h.
        time_t approachHeadwayTime;
        float approachDistance;
        // WorldTimer ms of the ranged pull cast this pull is waiting on, or 0.
        uint32 pullActionCastMs;
        ReactStates petReactState;
        // Per-command return mode: set by the pull/pullback command, restored
        // to the tank's default when the pull ends. Never sticky.
        bool commandPullback;
        bool commandActive;
        // The order said `ranged`; and the opening decided from it, the
        // config and the mob (DecideOpening). Both live and die with the command.
        bool commandRangedOrder;
        bool commandBodyOrder;
        bool commandStationary;
        bool commandWantsRanged;
        PullOpeningReason openingReason;
        bool pathReachable;
        bool hadPullBack;
        // Return leg for the pull in flight (see RequestPull): the command's
        // mode, or the tank's own "pull back" for an automatic pull.
        bool pullBackIntent;
        // A plain pull order requested no return (SuppressReturn); cleared when
        // the pull ends.
        bool returnSuppressed;
        uint32 commandJoinDelay;
        time_t returnStartTime;
    };

    class PullMultiplier : public Multiplier
    {
    public:
        PullMultiplier(PlayerbotAI* ai) : Multiplier(ai, "pull") {}

    public:
        float GetValue(Action* action) override;
    };

    class PossibleAdsStrategy : public Strategy
    {
    public:
        PossibleAdsStrategy(PlayerbotAI* ai) : Strategy(ai) {}
        std::string getName() override { return "ads"; }

    private:
        void InitCombatTriggers(std::list<TriggerNode*> &triggers) override;
    };

    class PullBackStrategy : public Strategy
    {
    public:
        PullBackStrategy(PlayerbotAI* ai) : Strategy(ai) {}
        std::string getName() override { return "pull back"; }

        void InitCombatTriggers(std::list<TriggerNode*>& triggers) override;
        void InitNonCombatTriggers(std::list<TriggerNode*>& triggers) override;
    };

    // Zero the wait window of every bot the given tank's pull holds, so each
    // one's own "pull hold expired" trigger releases it (stay + follow) on its
    // next tick. Used whenever the pull will not bring the party in: the tank
    // died, the return leg timed out, or the pull ended without aggro.
    void ReleaseHeldPartyNow(Player* tank);
}

using ai::PullStrategy;
