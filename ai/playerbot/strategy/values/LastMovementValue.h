#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/TravelNode.h"
#include "playerbot/CombatSpreadPolicy.h"
#include "playerbot/TravelRouteCachePolicy.h"
#include "playerbot/MagmaHazardPolicy.h"
#include "playerbot/RouteReplayPolicy.h"
#include "playerbot/FormationStationPolicy.h"
#include "playerbot/MovementReasonLogPolicy.h"
#include "playerbot/PlaceUnstickPolicy.h"
#include "playerbot/policy/combat/RangedApproachPolicy.h"
#include "../../../../runtime/StayArrivalPolicy.h"

namespace ai
{
    // Which return-false site fired on the last failed MoveTo/MoveTo2/
    // DispatchMovement call. Recorded in LastMovement::moveFailReason right
    // before each `return false` so the TravelMoveFailed row can say more
    // than the standalone navmesh probe bucket; 0 = none yet / last move
    // dispatched fine. Numbers are log codes, never reordered.
    enum MoveFailReason : uint32
    {
        MOVE_FAIL_NONE = 0,
        MOVE_FAIL_INVALID_DEST = 1,   // MoveTo2: destination failed isValid()
        MOVE_FAIL_CANT_MOVE = 2,      // MoveTo2: ai->CanMove() (root/stun/fear/fall/taxi/...)
        MOVE_FAIL_ARRIVED = 3,        // MoveTo2: already within targetPosRecalcDistance
        MOVE_FAIL_EMPTY_ROUTE = 4,    // MoveTo2: ResolveMovePath came back empty
        MOVE_FAIL_SHORTCUT_EMPTY = 5, // MoveTo2: makeShortCut cleared the path (far from route)
        MOVE_FAIL_SPECIAL = 6,        // MoveTo2: HandleSpecialMovement declined (portal/taxi/hearth)
        MOVE_FAIL_TRANSPORT = 7,      // MoveTo2: still on a transport past the special leg
        MOVE_FAIL_CLIPPED_EMPTY = 8,  // MoveTo2: ClipPath emptied the path (enemy/hazard/window)
        MOVE_FAIL_DISPATCH_SHORT = 9, // DispatchMovement: fewer than 2 points, nothing launched
        MOVE_FAIL_HAZARD_SHORT = 10,  // DispatchMovement: hazard rewrite left nothing to walk
        MOVE_FAIL_BAD_UNIT_TARGET = 11, // MoveTo(Unit*): null target or not in world
        MOVE_FAIL_NO_FORMATION = 12,  // MoveTo(Unit*): hostile target with no formation slot
        MOVE_FAIL_MAGMA = 13,         // MoveTo2: end point in magma, or magma right ahead (MagmaHazardPolicy.h)
        MOVE_FAIL_BOUND_RUN_MAP = 14, // MoveTo2: a bound run's bot never leaves the plan's map (BoundRunMapGuard.h)
        MOVE_FAIL_NO_LAND_PATH = 15,  // WalkChecked: no real navmesh path (NOPATH/shortcut/no progress)
        MOVE_FAIL_SUPPORT_WALK_PACK = 16, // DispatchMovement: the member's route crosses an idle pack during a stand pull (StandPullLeashPolicy.h)
        MOVE_FAIL_STAND_LEASH = 17,   // MoveTo2: the stand-leash policy holds this move (StandLeashJudgeMove)
    };

    inline const char* MoveFailReasonName(uint32 reason)
    {
        switch (reason)
        {
            case MOVE_FAIL_INVALID_DEST: return "invalid-dest";
            case MOVE_FAIL_CANT_MOVE: return "cantmove";
            case MOVE_FAIL_ARRIVED: return "arrived-recalc";
            case MOVE_FAIL_EMPTY_ROUTE: return "empty-path";
            case MOVE_FAIL_SHORTCUT_EMPTY: return "shortcut-empty";
            case MOVE_FAIL_SPECIAL: return "special";
            case MOVE_FAIL_TRANSPORT: return "transport";
            case MOVE_FAIL_CLIPPED_EMPTY: return "clipped-empty";
            case MOVE_FAIL_DISPATCH_SHORT: return "dispatch-short";
            case MOVE_FAIL_HAZARD_SHORT: return "hazard-short";
            case MOVE_FAIL_BAD_UNIT_TARGET: return "bad-unit-target";
            case MOVE_FAIL_NO_FORMATION: return "no-formation";
            case MOVE_FAIL_MAGMA: return "magma";
            case MOVE_FAIL_BOUND_RUN_MAP: return "bound-run-map";
            case MOVE_FAIL_NO_LAND_PATH: return "no-land-path";
            case MOVE_FAIL_SUPPORT_WALK_PACK: return "support-walk-pack";
            case MOVE_FAIL_STAND_LEASH: return "stand-leash";
            default: return "none";
        }
    }

    class LastMovement
    {
    public:
        LastMovement()
        {
            clear();
        }

        LastMovement(LastMovement& other)
        {
            taxiNodes = other.taxiNodes;
            taxiMaster = other.taxiMaster;
            lastFollow = other.lastFollow;
            lastAreaTrigger = other.lastAreaTrigger;
            lastTransportEntry = other.lastTransportEntry;
            lastPath = other.lastPath;
            routeCache = other.routeCache;
            lastMoveShort = other.lastMoveShort;
            nextTeleport = other.nextTeleport;
            fleeCount = other.fleeCount;
            lastFleeAttempt = other.lastFleeAttempt;
            fleeFailures = other.fleeFailures;
            spreadFailures = other.spreadFailures;
            lastSpreadStepMs = other.lastSpreadStepMs;
            fleeNoSpotMs = other.fleeNoSpotMs;
            memberFleeRefusedMs = other.memberFleeRefusedMs;
            memberFleeRefusedKey = other.memberFleeRefusedKey;
            moveFailReason = other.moveFailReason;
            movePathType = other.movePathType;
            splineId = other.splineId;
            splineTravel = other.splineTravel;
            splineWalk = other.splineWalk;
            travelDestSet = other.travelDestSet;
            travelDestMapId = other.travelDestMapId;
            travelDestX = other.travelDestX;
            travelDestY = other.travelDestY;
            travelDestZ = other.travelDestZ;
            cachedMovePathType = other.cachedMovePathType;
            positionMoveFailMs = other.positionMoveFailMs;
            moveTries = other.moveTries;
            magmaLogAt = other.magmaLogAt;
            swimHandoffLogAt = other.swimHandoffLogAt;
            swimSettleWindowMs = other.swimSettleWindowMs;
            swimSettleTries = other.swimSettleTries;
            breathUnderwaterSinceMs = other.breathUnderwaterSinceMs;
            breathSurfaceSinceMs = other.breathSurfaceSinceMs;
            breathRetrySinceMs = other.breathRetrySinceMs;
            breathDueCount = other.breathDueCount;
            breathDueLogMs = other.breathDueLogMs;
            breathSeenLogMs = other.breathSeenLogMs;
            routeReplayLogAt = other.routeReplayLogAt;
            magmaRefusal = other.magmaRefusal;
            shaftRefusal = other.shaftRefusal;
            placeUnstick = other.placeUnstick;
            stayWalk = other.stayWalk;
            formationStation = other.formationStation;
            movementReasonLog = other.movementReasonLog;
            rangedLosSearch = other.rangedLosSearch;
            moveEvent = Event();
        }

        void clear()
        {
            lastPath.clear();
            routeCache = TravelRouteCacheEntry();
            lastFollow = NULL;
            lastAreaTrigger = 0;
            lastTransportEntry = 0;
            lastFlee = 0;
            fleeCount = 0;
            lastFleeAttempt = 0;
            fleeFailures.Clear();
            spreadFailures.Clear();
            lastSpreadStepMs = 0;
            fleeNoSpotMs = 0;
            memberFleeRefusedMs = 0;
            memberFleeRefusedKey = 0;
            lastMoveShort = WorldPosition();
            nextTeleport = 0;
            moveFailReason = 0;
            movePathType = 0;
            splineId = 0;
            splineTravel = false;
            splineWalk = false;
            travelDestSet = false;
            travelDestMapId = 0;
            travelDestX = 0.0f;
            travelDestY = 0.0f;
            travelDestZ = 0.0f;
            cachedMovePathType = 0;
            positionMoveFailMs = 0;
            moveEvent = Event();
        }

        void Set(Unit* lastFollow)
        {
            setPath(TravelPath());
            this->lastFollow = lastFollow;
        }

        void setPath(TravelPath path)
        {
            lastPath = path;
            if (lastPath.empty())
                cachedMovePathType = 0;
        }

        // The bot was moved somewhere its route was not planned from (a teleport): the stored leg and the cache that
        // seeds a rebuild are geometry from the old position, and ResolveMovePath keeps a leg whose END still matches
        // the same destination, so the next travel turn would replay it and walk the bot back along it. The rest of the
        // movement memory (flee failures, timers, follow, the transport leg) is not stale and stays.
        void ClearRoute()
        {
            lastPath.clear();
            routeCache = TravelRouteCacheEntry();
            cachedMovePathType = 0;
        }
    public:
        std::vector<uint32> taxiNodes;
        ObjectGuid taxiMaster;
        Unit* lastFollow;
        uint32 lastAreaTrigger;
        uint32 lastTransportEntry;
        time_t lastFlee;
        // Number of flee actions dispatched in quick succession (within returnDelay of each
        // other). Used to detect a "subsequent" flee loop so spellcasting can take priority.
        uint32 fleeCount;
        // Wall-clock of the last dispatched flee, used to decide whether the next flee is
        // "subsequent" (close in time) or a fresh flee (window lapsed -> count resets).
        time_t lastFleeAttempt;
        // Failed headings only; each cache is scoped to its threat/friendly
        // anchor and map. Dispatches are observed before they can veto.
        FleeFailureMemory fleeFailures;
        FleeFailureMemory spreadFailures;
        // WorldTimer ms of the last spread/flee step-out dispatch. Throttles
        // RaidSpreadAction to one step per kSpreadStepCooldownMs so stacked
        // ranged bots settle instead of ping-ponging every tick. 0 = none yet.
        uint32 lastSpreadStepMs = 0;
        // WorldTimer ms of the last pool-bot flee search that found no spot
        // (PoolFleePolicy.h backoff). 0 = none.
        uint32 fleeNoSpotMs = 0;
        // WorldTimer ms of the last flee to a group member the pack veto refused (#947, PoolFleePolicy.h PoolFleeMemberBackedOff): the path
        // check is not repeated every tick while the bot is hit. 0 = none.
        uint32 memberFleeRefusedMs = 0;
        uint64 memberFleeRefusedKey = 0; // the refused member (a guid key): another member is read at once
        TravelPath lastPath;
        // What the last long-route rebuild was asked and produced (TravelRouteCachePolicy.h):
        // lets ResolveMovePath keep a partial route for a few seconds instead of rebuilding
        // it every turn. One entry per bot; cleared with the rest of the movement state.
        TravelRouteCacheEntry routeCache;
        WorldPosition lastMoveShort;
        time_t nextTeleport;
        // MoveFailReason above: which return-false site fired last (0 = none
        // yet / last move dispatched fine). Stamped right before each
        // `return false` so the TravelMoveFailed row can say more than the
        // navmesh probe bucket; cleared on success paths.
        uint32 moveFailReason;
        // The core PathFinder's type for MoveTo2's own route on its last try
        // (WorldPosition::LastPathStepType; 0 = no pathfinding on that try).
        // The FAILED action-log line shows it (MoveFailNotePolicy.h).
        uint32 movePathType = 0;
        // Spline id launched by DispatchMovement's own MovebyPath, so a travel leg still in flight can be told
        // from another movement owning the spline (TravelLegChainDue). 0 = none / not our leg.
        uint32 splineId = 0;
        // True when the stamped spline was launched by an actual travel dispatch (MoveToTravelTargetAction):
        // only such a leg may be chained (TravelLegChainDue); other module legs keep splineId above for swim state.
        bool splineTravel = false;
        // Walk/run mode the stamped spline was launched with: a dispatch that wants the other mode never retains it.
        bool splineWalk = false;
        // Destination of the last travel dispatch, recorded by MoveToTravelTargetAction::Execute, so a replacement
        // travel order (a new destination) can interrupt the leg still walking to the previous one.
        bool travelDestSet = false;
        uint32 travelDestMapId = 0;
        float travelDestX = 0.0f, travelDestY = 0.0f, travelDestZ = 0.0f;
        // Cached PathType matching lastPath so route-cache hits preserve live-navmesh
        // classification across subsequent DispatchMovement calls.
        uint32 cachedMovePathType = 0;
        // WorldTimer ms of the last "move to position" (a stay, guard or pull
        // anchor) that failed; 0 = the last one did not. The run leader reads it
        // for the lead bot (DungeonRun::Facts::leadMoveFailed, PositionMoveFailing).
        uint32 positionMoveFailMs = 0;
        // MoveTo2 / MoveTo(Unit*) tries so far (each resets moveFailReason and movePathType
        // first); the FAILED line's note shows a reason only when a try happened during
        // that Execute (MoveFailNoteReason). clear() leaves it alone.
        uint32 moveTries = 0;
        // Wall-clock of the last "move refused: magma" log line (one per bot
        // per 10 s, MovementActions.cpp); clear() leaves it alone.
        time_t magmaLogAt = 0;
        // Wall-clock of the last "swim hand-off" log line (one per bot per 10 s, MovementActions.cpp);
        // clear() leaves it alone.
        time_t swimHandoffLogAt = 0;
        // The swim settle's retry budget (SettleSwimZ): orders in the window opened at swimSettleWindowMs. clear() leaves them
        // alone, so a move's clear cannot refill a budget that is already spent.
        uint32 swimSettleWindowMs = 0;
        uint32 swimSettleTries = 0;
        // The breath watchdog's clock (BotSwimPolicy.h BreathWatchStep): ms it has been under water continuously (0 = not under),
        // the ms the current surfacing started (0 = not surfacing), and the ms a timed-out surfacing gave movement back (0 = no
        // retry window). clear() leaves them alone: a move's clear must not end a surfacing or restart the unknown-timer clock.
        uint32 breathUnderwaterSinceMs = 0;
        uint32 breathSurfaceSinceMs = 0;
        uint32 breathRetrySinceMs = 0;
        // The debug count of the breath watch: how many ticks the trigger found a surfacing due (0 = never), and the ms of the
        // last bot-event row that said so (one row per bot per 30 s). clear() leaves both alone, as it leaves the clock.
        uint32 breathDueCount = 0;
        uint32 breathDueLogMs = 0;
        // The ms of the last BreathWatchSeen row (one per bot per 30 s while the trigger reaches it under water). clear() leaves
        // it alone, as it leaves the clock.
        uint32 breathSeenLogMs = 0;
        // Wall-clock of the last "route replay kept the stored leg" line (one
        // per bot per kRouteReplayLogSeconds, MovementActions.cpp); clear()
        // leaves it alone.
        time_t routeReplayLogAt = 0;
        // The destination the magma guard refused last (MagmaHazardPolicy.h):
        // MoveTo2 refuses it again from memory, without terrain queries, for
        // kMagmaRefusalSeconds. clear() leaves it alone too.
        MagmaRefusal magmaRefusal;
        // The destination refused at a shaft (RouteReplayPolicy.h): MoveTo2
        // backs off from the same origin->destination cell for kShaftRefusalMs.
        // clear() leaves it alone so StopMoving cannot erase the back-off.
        ShaftRefusal shaftRefusal;
        // The navmesh-island unstick clock and cooldown (PlaceUnstickPolicy.h), fed by MoveTo2's
        // dispatch result (MovementAction::TryPlaceUnstick); clear() leaves it alone (a move's clear
        // must not restart the clock or end the cooldown).
        PlaceUnstickState placeUnstick;
        // The stay walk's failures and back-off (StayArrivalPolicy.h StayWalkBackoff), read by
        // "return to stay position" and its trigger; clear() leaves it alone (a move's clear
        // must not end a back-off the stay walk earned).
        TortoiseBots::StayWalkBackoff stayWalk;
        // The formation slot walk's state (FormationStationPolicy.h), shared by
        // its trigger, its action and the follow action's yield. clear() leaves
        // it alone: a move's clear must not lose the hysteresis mid-walk.
        FormationStationMemory formationStation;
        // The movement reason log's rate limit (MovementReasonLogPolicy.h).
        // clear() leaves it alone so a move's clear cannot reset the throttle.
        MovementReasonLogState movementReasonLog;
        // Out-of-LOS spot search rate limit and retry counter (RangedApproachPolicy.h);
        // clear() leaves it alone so MoveTo2 arrival clears do not wipe the retry count.
        RangedLosSearchState rangedLosSearch;
        Event moveEvent;
    };

    class LastMovementValue : public ManualSetValue<LastMovement&>
    {
    public:
        LastMovementValue(PlayerbotAI* ai) : ManualSetValue<LastMovement&>(ai, data) {}
    private:
        LastMovement data = LastMovement();
    };

    class StayTimeValue : public ManualSetValue<time_t>
    {
    public:
        StayTimeValue(PlayerbotAI* ai) : ManualSetValue<time_t>(ai, 0) {}
    };

    class LastLongMoveValue : public CalculatedValue<WorldPosition>
    {
    public:
        LastLongMoveValue(PlayerbotAI* ai) : CalculatedValue<WorldPosition>(ai, "last long move", 30) {}

        WorldPosition Calculate() override;
    };


    class HomeBindValue : public CalculatedValue<WorldPosition>
    {
    public:
        HomeBindValue(PlayerbotAI* ai) : CalculatedValue<WorldPosition>(ai, "home bind", 30) {}

        WorldPosition Calculate() override;

        virtual std::string Format() override;
    };
}
