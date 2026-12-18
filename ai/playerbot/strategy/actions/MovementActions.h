#pragma once
#include "playerbot/PlayerbotAI.h"

#include "playerbot/strategy/Action.h"
#include "playerbot/strategy/NamedObjectContext.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/TravelNode.h"
#include "WaypointMovementGenerator.h"
#include "playerbot/strategy/values/HazardsValue.h"
#include "playerbot/strategy/values/LastMovementValue.h"
#include "../../policy/loot/CreatureAuraKeepoutPolicy.h"
#include "playerbot/policy/dungeon/LedgeStepDownPolicy.h"
#include "playerbot/policy/combat/SetBehindPolicy.h"
#include "playerbot/policy/combat/MeleeFacingPolicy.h"
#include "playerbot/MagmaHazardPolicy.h"
#include "playerbot/policy/combat/RunnerLiquidPolicy.h"
#include "playerbot/policy/combat/TankFacingPolicy.h"
#include "playerbot/policy/combat/StandPullLeashPolicy.h"
#include "playerbot/policy/loot/LootApproachPolicy.h"
#include <atomic>
#include <cstdint>
#include <set>

namespace ai
{
    class MovementAction;
    class IdleMobVeto;

    // The move body of a carrier's escape (DungeonActions.cpp): the universal bomb runout and the flee_on_aura row
    // both call it. Declared here so it can plan a move through MovementAction's route API without that API becoming
    // public (the friend below).
    bool RunOutFromGroup(MovementAction& mover, PlayerbotAI* ai, Player* bot, float radius, bool requireHealer);

    // The deep water the bot stands in (AiPlayerbot.DungeonRunSwim): `level` and `groundZ` under its own spot. False on dry land
    // or in shallower water (a wade), in magma or slime, and with the swim knob off. The stay action's trigger and the settle share
    // this gate, so only a bot that floats is asked to.
    bool DeepWaterUnder(Player* bot, float& level, float& groundZ);

    // The liquid under the bot's own point, as the core reads it for the bot's own IsUnderWater (vmap liquid, then the map grid):
    // `level` is the surface, `floorZ` the liquid's floor, `hazard` is true for lava or slime. False when there is no water at the
    // bot's point or it stands above it. It does not need a loaded map grid, so it holds in model-only dungeons (Blackfathom Deeps).
    bool BotLiquidRead(Player* bot, float& level, float& floorZ, bool& hazard);

    // Keeps a bot's swimming flag and speed in step with the deep water under it: every AI tick, and before a move, a
    // bot in deep open water floats and swims (a module walk/swim leg keeps the state it was launched with until it ends).
    void UpdateBotSwimmingState(PlayerbotAI* ai, Player* bot);

    // Whether a point on the bot's map is deep open swim water (the swim route lowering's test): a swim leg whose end is
    // not such a point is stepping out onto a walk point.
    bool IsDeepSwimWaterAt(Player* bot, const WorldPosition& pos);

    // The last TRAVEL_SWIM_EXIT_CHAIN_REMAIN_MS of the bot's own swim leg (spline `ownSplineId`) whose end is not deep water:
    // the walk leg out of the water may take over from it.
    bool SwimExitTailDue(Player* bot, uint32 ownSplineId);

    // A bot left standing in deep water is settled onto its swim z (BotSwimPolicy.h ShouldSettle): the navmesh holds deep water on
    // its surface and a goal's ground probe finds the lake floor, so an idle bot stands on the water or under it until it drowns.
    // One vertical move, only while no generator owns the bot (a boss mover, a spline), inside `followRange` of `anchor` -- unless
    // it is under water and must come up -- and, in combat, only while its breath timer runs out. `anchor` may be null (a stay:
    // the bot's own spot). Bounded to BotSwimPolicy::kSettleTriesPerWindow orders a window. True: the settle move went out.
    bool SettleSwimZ(PlayerbotAI* ai, Player* bot, Unit* anchor, float followRange);

    // The breath watchdog's move (BotSwimPolicy.h BreathWatchStep): under water with the core's breath timer below the low line
    // (or an unknown timer after kBreathUnknownMs under water), swim straight up to the liquid level + 1 and hold there until the
    // timer is full again (the core stops it), at most kBreathSurfaceMaxMs per surfacing. Runs for every bot every AI tick, from
    // the "breath low" trigger of the dungeon strategy in both engines, so an idle, following or fighting bot cannot drown. True:
    // the surfacing move went out (or was held) this tick.
    bool SurfaceForBreath(PlayerbotAI* ai, Player* bot);

    // Opt-in movement reason log (AiPlayerbot.MovementReasonLog,
    // MovementReasonLogPolicy.h): one rate-limited line for a point move an
    // out-of-combat grouped bot issues.
    void LogMovementReason(PlayerbotAI* ai, Player* bot, char const* actionName, char const* kind,
        uint32 mapId, float x, float y, float z);

    // True while SurfaceForBreath owns the bot's movement: other movement orders wait until the surfacing ends.
    bool SurfacingForBreath(PlayerbotAI* ai);

    // Whether `target` is this bot's explicit attack target and the order is not the run's own (its automated mark is different or
    // empty): player control first. The reach, chase dispatch and route supervision carry this identity so only movement serving
    // that unit is exempt from the stand-pull leash.
    bool StandPullPlayerOrdered(PlayerbotAI* ai, Unit* target);
    bool StandPullPlayerOrdered(PlayerbotAI* ai, ObjectGuid const& target);

    // dmn-r10: the ONE stand-leash movement policy's glue (StandPullLeashPolicy.h StandLeashJudgeMove; defined in ReachTargetActions.cpp).
    // Every movement source of a run member asks here while a stand pull's leash holds it (the window from the pull order until the
    // pack is in melee at the stand, then the fight). All of them are false / Allow for the run's lead bot, with no leash, and for
    // the Hazard source.
    // StandLeashHoldsMember: a leash holds this member (a run member, not the lead bot, the window or the fight running).
    bool StandLeashHoldsMember(PlayerbotAI* ai, Player* bot);
    // The route guard rides this member's move dispatch (MoveTo2's supportWalkRouteGuard).
    bool StandLeashRouteGuardOn(PlayerbotAI* ai, Player* bot, StandLeashSource source);
    // The destination rule: Allow, Hold (the move is not made) or ToEdge (made to the returned point inside the edge).
    StandLeashMoveVerdict StandLeashJudgeDestination(PlayerbotAI* ai, Player* bot, StandLeashSource source, float x, float y, float z,
        ObjectGuid const& servedTarget = ObjectGuid());
    // The route rule: whether the move along `route` (the member first, the destination last, 3D) passes an idle pack's aggro range.
    bool StandLeashRouteVetoed(PlayerbotAI* ai, Player* bot, StandLeashSource source, std::vector<WorldPosition> const& route,
        ObjectGuid const& servedTarget = ObjectGuid());
    // A move that cannot state its route (the core chase) with an idle unit in the read: no walk.
    bool StandLeashRouteUnstated(PlayerbotAI* ai, Player* bot, StandLeashSource source);
    // A friendly reach's chase under the leash: Free (no leash: the core chase as before), Held, or Point (a point move to x y z, the
    // patient's own place or the edge toward it: a chase generator would follow the patient out of the edge).
    enum class StandLeashChase : std::uint8_t { Free, Held, Point };
    StandLeashChase StandLeashFriendlyChase(PlayerbotAI* ai, Player* bot, Unit* target, float& x, float& y, float& z);
    // The pull window is kept while the leash's window phase runs (PullHoldExpiredTrigger).
    bool StandLeashKeepsJoinDelayFor(PlayerbotAI* ai, Player* bot);
    // The pet attack command / the mage's Blink along `heading` for `jumpYd`: held under the leash.
    bool StandLeashPetHeld(PlayerbotAI* ai, Player* bot, Unit* target);
    bool StandLeashBlinkHeld(PlayerbotAI* ai, Player* bot, float heading, float jumpYd);
    // The one guarded route object: a guarded launch's spline id is recorded; the per-tick supervision (the host's engine tick) judges
    // any other spline that replaces it with the same guard and stops one that fails it.
    void StandLeashRouteRemember(Player* bot, StandLeashSource source);
    void StandLeashRouteForget(Player* bot);
    void StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot);
    // The host's walk-backs (TbOrders.cpp): refused when the route to the point passes an idle pack; the move they start is recorded.
    bool StandLeashWalkBackVetoed(PlayerbotAI* ai, Player* bot, float x, float y, float z);
    // Records the launched point move AND reads the spline the core launched against the live idle packs at once (stopped on the spot when
    // it fails; false then). The recheck clock starts after the read.
    bool StandLeashWalkBackRemember(PlayerbotAI* ai, Player* bot);
    // Maraudon orange step 286: a leashed member keeps the row's keep-out + kStandLeashRingClearYd from every ringed unit
    // (StandPullLeashPolicy.h), during the stand pull only. StandLeashEndRinged: the point lies in an ordinary keep-out ring OR in that
    // wider clear radius (the leash's walks and hold points ask it); `rings` (when given) receives the ringed units of the read, the ones
    // a ringed walk's end point is clamped out of. StandLeashRingStepOut: a leashed member inside the clear radius gets the point to step
    // out to (one per kStandPullWalkBackMs) when that point stays within kStandRingStepOutMaxYd of the stand and is not nearer to an idle
    // pack than the member's spot; false when it is clear, not leashed, or no such point exists (the member keeps its place).
    bool StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z);
    bool StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z, std::vector<StandLeashRingUnit>* rings);
    bool StandLeashEndRinged(PlayerbotAI* ai, Player* bot, float x, float y, float z); // the member's own form: asks StandLeashHoldsMember
    // The plain keep-out ring, no clear radius: a walk of a member no stand pull holds (the fight tether outside a pull).
    bool StandLeashEndKeepout(PlayerbotAI* ai, float x, float y, float z);
    bool StandLeashRingStepOut(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz);
    // dmn-r10 (Codex r10): the ONE gate of the core chase (MoveChase: its generator plans and re-plans its own route, which no guard
    // reads). True while a leash holds the member with an idle pack near the navmesh route to the move's END POINT (aggro radius plus
    // kStandLeashChaseSlackYd): no core chase or follow starts or goes on (ChaseTo walks the guarded route to the chase goal instead;
    // StandLeashRouteSupervise ends any chase that runs anyway, on every engine tick). Codex r19: the end point is the follow slot or
    // the chase offset the generator pathfinds to, never the target's own position (a follow to a formation slot beyond a bend took a
    // route the target's position never shows).
    bool StandLeashCoreChaseHeld(PlayerbotAI* ai, Player* bot, float endX, float endY, float endZ);
    // A pet already on a unit the leash holds it from is recalled (GenericActions.cpp; the host's engine tick).
    void StandLeashPetSupervise(PlayerbotAI* ai, Player* bot);

    // #947 (mara-10): what the reach action does with a runner this tick (RunnerLiquidPolicy.h DecideRunnerChase): Chase, Stop at the
    // edge of a damaging liquid (magma, dark water or a damage-spell liquid) the chase would enter, or WalkOut when the bot itself
    // stands in one (`exit*` then holds the nearest dry floor point; none found reads as Stop). Never remembered: judged every tick.
    // A target that is not a runner is not even read.
    // The decision alone (no exit point search): a runner a normal pick should skip is one this does not answer Chase for.
    RunnerChase RunnerChaseNow(Player* bot, Unit* target);
    // No pick for a runner the reach action would stop at the liquid's edge (see MovementActions.cpp).
    bool RunnerNotPicked(PlayerbotAI* ai, Player* bot, Unit* unit);
    RunnerChase DecideRunnerChaseAt(Player* bot, Unit* target, bool runner, float& exitX, float& exitY, float& exitZ, DryExitCache& cache);

    class MovementAction : public Action
    {
    public:
        MovementAction(PlayerbotAI* ai, std::string name) : Action(ai, name) {}

        // dmn-r10: which movement source this action's moves are (the stand-leash policy's row). PointMove unless an action names it.
        StandLeashSource leashSource = StandLeashSource::PointMove;
        // The player-issued attack target this action's movement serves (empty: none). Only the reach/chase of that unit sets it.
        ObjectGuid leashOrderedTarget;
        // The source for the length of a scope: an action names what it is doing before its moves, and the name is put back after.
        struct LeashSourceScope
        {
            LeashSourceScope(MovementAction& a, StandLeashSource s) : action(a), previous(a.leashSource) { a.leashSource = s; }
            ~LeashSourceScope() { action.leashSource = previous; }
            LeashSourceScope(LeashSourceScope const&) = delete;
            LeashSourceScope& operator=(LeashSourceScope const&) = delete;
        private:
            MovementAction& action;
            StandLeashSource previous;
        };
        // The ordered target for the length of a scope: the moves inside serve that unit, and the stand leash lets them through.
        struct LeashOrderScope
        {
            LeashOrderScope(MovementAction& a, ObjectGuid const& target) : action(a), previous(a.leashOrderedTarget)
            {
                a.leashOrderedTarget = target;
            }
            ~LeashOrderScope() { action.leashOrderedTarget = previous; }
            LeashOrderScope(LeashOrderScope const&) = delete;
            LeashOrderScope& operator=(LeashOrderScope const&) = delete;
        private:
            MovementAction& action;
            ObjectGuid previous;
        };

        // The FAILED line's detail: the move's fail reason, the bot's water state
        // and the path type of its own route (MoveFailNotePolicy.h).
        std::string GetFailNote() override;
        void BeforeExecute() override;
    private:
        uint32 failNoteMark = 0; // LastMovement::moveTries before this Execute
    public:

        static bool MinimalMove(PlayerbotAI* ai);
        static bool UseTransport(PlayerbotAI* ai, uint32 entry, WorldPosition dockPosition, WorldPosition exitPosition, bool doTeleport);

        // BOTPERF window counters for ResolveMovePath: a call answered from the cached
        // route is a reuse, a call that plans the route again is a rebuild. BotManager
        // reads and resets both when it writes the BOTPERF line.
        static bool LaunchLandWalk(Player* bot, const WorldPosition& endPos, bool walk = false, uint32* pathTypeOut = nullptr,
            char const* actionName = "land walk");
        static std::atomic<uint32_t> routeReuseCount;
        static std::atomic<uint32_t> routeRebuildCount;
    protected:
        friend bool RunOutFromGroup(MovementAction& mover, PlayerbotAI* ai, Player* bot, float radius,
                                    bool requireHealer);

        bool ChaseTo(WorldObject *obj, float distance = 0.0f, float angle = 0.0f);
        // dmn-r10 (Codex r10): ChaseTo's one branch while StandLeashCoreChaseHeld: no core chase, the guarded walk to the chase goal.
        bool StandLeashGuardedChase(WorldObject* obj, float distance, StandLeashSource source = StandLeashSource::HostileReach);
        // The follow's one branch while StandLeashCoreChaseHeld: no core follow, the guarded walk to the formation slot itself (a walk
        // to the point on the member's side of the target dropped the slot, and reported arrival only because the member stood within
        // the follow distance). The slot is what arrival is measured against; a refused route holds the member where it stands.
        bool StandLeashGuardedFollow(float slotX, float slotY, float slotZ);
        // The goal the last guarded chase walk sent (dmn-r11 F2): not sent again while it runs and the target has not moved.
        bool leashChaseGoalOn = false;
        float leashChaseGoalX = 0.0f, leashChaseGoalY = 0.0f, leashChaseGoalZ = 0.0f;
        // The same for the guarded follow's slot.
        bool leashFollowGoalOn = false;
        float leashFollowGoalX = 0.0f, leashFollowGoalY = 0.0f, leashFollowGoalZ = 0.0f;
        bool MoveNear(uint32 mapId, float x, float y, float z, float distance = sPlayerbotAIConfig.contactDistance);
        bool FlyDirect(const WorldPosition &startPosition,  const WorldPosition &endPosition , WorldPosition& movePosition, TravelPath movePath);

        inline bool MoveTo(const WorldPosition& location, bool idle = false, bool react = false, bool noPath = false, bool ignoreEnemyTargets = false, const char* castCancelSite = nullptr, bool supportWalkRouteGuard = false)
        {
           return MoveTo(location.mapId, location.x, location.y, location.z, idle, react, noPath, ignoreEnemyTargets, castCancelSite, supportWalkRouteGuard);
        }

        static bool UseTaxi(PlayerbotAI* ai, uint32 entry = 0, bool needNpc = true);


        bool WaitForTransport();


        TravelPath ResolveMovePath(const WorldPosition& startPosition,
            const WorldPosition& endPosition,
            Unit* mover,
            LastMovement& lastMove);

        bool HandleSpecialMovement(TravelPath& path);

        void UpdateFlyingState(WorldPosition& movePosition,
            float totalDistance,
            float originalZ,
            float maxDist,
            bool isWalking);

        // False when the path leads nowhere (fewer than two points): nothing was launched. `supportWalkRouteGuard` asks
        // StandLeashRouteVetoed on the points the launch gets (resolved, hazard-rewritten, air-trimmed,
        // height-clamped), behind the bot's own start, before the launch: a support walk that would cross an idle pack is no
        // walk at all. `exactRoute`: the caller's points are the checked route, so the hazard rewrite and the stored-leg
        // replay (which both re-path it) are skipped.
        bool DispatchMovement(TravelPath movePath, bool generatePath, bool masterWalking, bool exactRoute = false, bool supportWalkRouteGuard = false, bool travelDispatch = false);
        // The navmesh-island unstick (AiPlayerbot.DungeonRunPlaceUnstick, PlaceUnstickPolicy.h): feeds a
        // failed MoveTo2 dispatch into the NOPATH clock and teleports the bot to its master once the
        // policy says so. True when the bot was teleported.
        bool TryPlaceUnstick(LastMovement& lastMove);
        // The landing spot of that teleport (issue #982): the core's near point beside the master, else his own spot; false when neither
        // has ground, sight and no liquid within PlaceUnstickLandingOk's bounds.
        bool PlaceUnstickLandingSpot(Player* master, float& x, float& y, float& z);
        // MoveTo2's swim hand-off (SwimPathPolicy.h ChooseSwimHandoff). Moving (MoveTo2 returns true),
        // Refused (a guard refused its line: MoveTo2 returns false), NotTaken (MoveTo2 goes on).
        // Round 1: takes MoveTo2's packHold (a follow that holds never hands off) and ignoreEnemyTargets
        // for the hand-off route's own ClipPath. supportWalkRouteGuard: the hand-off is a support walk, so every
        // route it launches is checked against the idle packs first, and one the core would re-path after the
        // check is refused (a route it cannot check is never walked).
        enum class SwimHandoffResult { NotTaken, Moving, Refused };
        SwimHandoffResult SwimHandoff(const WorldPosition& startPos, const WorldPosition& endPos,
            TravelPath& movePath, LastMovement& lastMove, PackHoldResult* packHold, bool ignoreEnemyTargets,
            bool supportWalkRouteGuard);

        Unit* GetMover(Player* bot);

        // packHold non-null: the route also ends just outside the aggro radius of the first
        // unpulled hostile creature on it (dungeon hold-before-pack follow); see ClipPath.
        // supportWalkRouteGuard: the move is a support walk under the pull window's hold, so the
        // route the dispatch finishes with is checked against idle packs before it launches.
        // exactRoute non-null: dispatch exactly these points, skipping route reuse, the shortcut,
        // the clip and the hazard rewrite (the mine step-out scores the route it will walk).
        bool MoveTo2(const WorldPosition& endPosRequested, bool idle = false, bool react = false, bool noPath = false, bool ignoreEnemyTargets = false, PackHoldResult* packHold = nullptr, const char* castCancelSite = nullptr,
            std::vector<WorldPosition> const* exactRoute = nullptr, bool supportWalkRouteGuard = false);

        bool MoveTo(uint32 mapId, float x, float y, float z, bool idle = false, bool react = false, bool noPath = false, bool ignoreEnemyTargets = false, const char* castCancelSite = nullptr, bool supportWalkRouteGuard = false);
        // A chase to a unit walks through the same interrupt: the site names the reason there too.
        bool MoveTo(Unit* target, float distance = 0.0f, const char* castCancelSite = nullptr);
        // supportWalkRouteGuard rides each candidate walk's own dispatch (the near point is the core's, not a checked line).
        bool MoveNear(WorldObject* target, float distance = sPlayerbotAIConfig.contactDistance, IdleMobVeto const* veto = nullptr, bool supportWalkRouteGuard = false);
        // One checked step on land (LandWalkPolicy.h): asks the core for a real
        // navmesh path with steep slopes excluded and walks it only when the
        // answer is NORMAL (or an INCOMPLETE that closes the gap); NOPATH, a
        // shortcut and not-using-path refuse. In water, on a transport, flying
        // or dead the checked walk does not apply (false, the caller decides).
        bool WalkChecked(const WorldPosition& endPos, bool walk = false);
        float GetFollowAngle();
        bool Follow(Unit* target, float distance = 0);
        bool Follow(Unit* target, float distance, float angle);
        float MoveDelay(float distance);
        void HoldTransportFollow();
        bool FollowOnTransport(Unit* target);

        void WaitForReach(float distance);
        void WaitForReach(const Movement::PointsArray& path);

        bool IsMovingAllowed(Unit* target);
        bool IsMovingAllowed(uint32 mapId, float x, float y, float z);
        // A place the bot can stand, path to and see from: valid map
        // coordinates, a navmesh path, line of sight to visibleFromPosition and
        // no hazard. Shared by point moves that must not end inside geometry.
        bool IsValidPosition(const WorldPosition& position, const WorldPosition& visibleFromPosition);
        bool IsHazardNearPosition(const WorldPosition& position, HazardPosition* outHazard = nullptr);
        // AiPlayerbot.AvoidCreatureAuras: when the follow goal lies inside a
        // listed creature's hazard, approach, hold or back off outside it
        // (PlanCreatureAuraFollow) instead of following in. True when it
        // handled the follow this tick (moved or held); false to follow normally.
        bool HoldFollowOutsideKeepout(Unit* target, float distance, float angle);
        // The same for a chase: when the chase goal (the target for melee)
        // lies inside a listed creature's hold ring, approach, hold or back
        // off outside it instead of chasing in. True when it handled the
        // chase this tick; false to chase normally.
        bool HoldChaseOutsideKeepout(WorldObject* target, float distance);
        // The follow slot (target position plus `distance` at `angle`) probed
        // at the z the core will MOVE the bot to (MagmaHazardPolicy.h,
        // ai::MagmaAtMoveZ: the core's UpdateAllowedPositionZ clamp), or a
        // route to it that walks into magma after dry ground. A sinking slot
        // is walked to at the dry navmesh z by the module (the slot, else
        // behind the leader) and the native follow resumes once it clears; a
        // hold only when no dry navmesh point exists. On an instance map only,
        // never while the bot itself stands in magma. True when it handled
        // the follow this tick; false to follow normally.
        bool HoldFollowOutOfMagma(Unit* target, float distance, float angle);
        // The same for the chase goal MoveChase is handed (`distance` from the
        // target at `angle` off the target's facing): held, no tank pass.
        // `angle` must be the final one given to MoveChase, so the guard plans
        // against the same point the core chase walks to. A zero distance is a
        // melee chase: the core picks a random attack point on a ring around
        // the target, so HoldMeleeChaseOutOfMagma decides. True when it
        // handled the chase this tick; false to chase normally.
        bool HoldChaseOutOfMagma(WorldObject* target, float distance, float angle);
        // The zero-offset chase: the core paths to a random attack point on
        // the melee ring around the target, so the ring is sampled at eight
        // bearings (MagmaHazardPolicy.h: ai::PlanMeleeRing). All dry: the
        // core's pick stands. Mixed: MoveChase on the dry bearing nearest
        // the bot, with an explicit angle the core honours for a nonzero
        // offset. All magma: held. True when it handled the chase.
        bool HoldMeleeChaseOutOfMagma(WorldObject* target);
        // AiPlayerbot.AvoidCreatureAuras: true when a move's end point lies in
        // a listed creature's ring (rear flank, set behind, move out of
        // collision refuse it; the hazard registry only bends the path). A
        // tank in combat is exempt, the player's attack target is skipped.
        // `z` is the end point's height (the snapshot counts one floor only).
        bool EndPointInCreatureAuraKeepout(float x, float y, float z);
        bool Flee(Unit *target);
        // Pool-bot flee: one checked point step of `distance` away from
        // target (fanned to the sides), false when no spot is usable.
        bool FleeStepAway(Unit* target, float distance);
        bool FleeAlongLeadTrail(Unit* target, float distance, IdleMobVeto const& idleMobs, uint32 nowMs);
        // Flee bookkeeping after a dispatched flee move (loop count for
        // FleeMultiplier, lastFlee, failed-heading observation).
        void NoteFleeDispatch(Unit* target, float heading, float startDistance, uint32 nowMs);
        // Inside a dungeon, a bot stranded on a navmesh island (a raised dais
        // or ledge the mesh does not link to the floor) steps off the edge
        // towards `target` the way a player would: a two-leg move without the
        // navmesh (flat over the edge, then down) to walkable floor 2-8 yd
        // lower, clear of lava, slime and hazards, with a complete path to the
        // target. Paced per action (LedgeStepDownClock); true only when that
        // move was launched. See LedgeStepDownPolicy.h.
        bool StepDownOffLedge(Unit* target);
        void ClearIdleState();
        void UpdateMovementState();

        bool isPossible() override;
        bool isUseful() override;

        void CreateWp(Player* wpOwner, float x, float y, float z, float o, uint32 entry, bool important = false);
        float GetAngle(const float x1, const float y1, const float x2, const float y2);

        // Used when this action is executed as a reaction
        bool ShouldReactionInterruptCast() const override { return true; }
        bool ShouldReactionInterruptMovement() const override { return true; }

    private:
        bool GeneratePathAvoidingHazards(std::vector<WorldPosition>& movePath);
        // Shared by the follow and chase keep-out holds: plan against each
        // listed creature near the bot for goal (gx, gy, gz), then (ax, ay) if
        // the first is clear; `engaged` carries the hysteresis, `nativeType` is
        // the core generator (follow or chase) stopped when holding.
        // `first` (the chase target) is planned against before the cached
        // 15 yd list, so a target that is itself a keep-out creature is
        // known from any distance. `tankChase`: the bot is a tank on a chase,
        // which skips the rows that give tanks a pass.
        bool HoldOutsideKeepout(float gx, float gy, float gz, float ax, float ay, ObjectGuid& engaged,
            MovementGeneratorType nativeType, Unit* first = nullptr, bool tankChase = false);

        LedgeStepDownClock ledgeStepDown;
        // The keep-out creature the last follow decision held, approached or
        // backed off from (empty when it followed normally): goal hysteresis.
        ObjectGuid keepoutFollowEngaged;
        // The follow target the last magma hold re-pointed at distance 0
        // (HoldFollowOutOfMagma, empty when the native follow runs at its own
        // slot). The follow generator keeps that distance through Follow's
        // FOLLOW_MOTION_TYPE early return, so the clearing slot must send a
        // fresh MoveFollow at the caller's distance and angle.
        ObjectGuid magmaFollowEngaged;
        // Magma guard per-tick cost (MagmaHazardPolicy.h, kMagmaRecheckYd /
        // kMagmaRecheckMs): the follow slot and the chase goal checked last,
        // with the verdict. A memo hit answers before any terrain query: a dry
        // verdict returns at once, and only a held one pays the own-spot and
        // plan work. `hazard` is the refusal point for the log; `targetHeld`
        // is the follow target's own spot, for PlanMagmaFollow.
        struct MagmaSlotMemo
        {
            bool valid = false;
            bool held = false;
            bool targetHeld = false;
            float x = 0.0f, y = 0.0f;
            WorldPosition hazard;
            uint32 atMs = 0;
            // A dry navmesh point the guard walks the follower to instead of
            // the core's sinking slot (the slot itself, else behind the
            // leader). `escape` false: no dry point, the follower holds.
            bool escape = false;
            float escapeX = 0.0f, escapeY = 0.0f, escapeZ = 0.0f;
        };
        MagmaSlotMemo magmaFollowMemo;
        MagmaSlotMemo magmaChaseMemo;
        // The melee ring's last sampled verdicts (HoldMeleeChaseOutOfMagma):
        // reused while the target, its radius and the ring centre are inside
        // the re-check window, so a held melee chase costs no ring queries.
        // A memo hit answers before the reach check and the target's liquid:
        // `held` false is a dry ring; `targetHeld` says the target's own spot
        // was wet (the ring verdicts are not sampled then).
        bool magmaRingMemoValid = false;
        bool magmaRingMemoHeld = false;
        bool magmaRingMemoTargetHeld = false;
        ObjectGuid magmaRingMemoTarget;
        float magmaRingMemoX = 0.0f, magmaRingMemoY = 0.0f, magmaRingMemoRadius = 0.0f;
        uint32 magmaRingMemoAtMs = 0;
        bool magmaRingMemoInMagma[ai::kMeleeRingSamples] = {};
        WorldPosition magmaRingMemoMagmaAt;
        // The same for chase decisions (HoldChaseOutsideKeepout).
        ObjectGuid keepoutChaseEngaged;
        // Bounded chase hold: the target held on, since when, and the last
        // hold tick (a pause longer than kCreatureAuraChaseHoldGapMs restarts it).
        ObjectGuid keepoutChaseHoldTarget;
        uint32 keepoutChaseHoldSinceMs = 0;
        uint32 keepoutChaseHoldLastMs = 0;
        // The melee chase re-pointed onto a dry magma-ring bearing
        // (HoldMeleeChaseOutOfMagma): the target and the body-relative angle
        // handed to MoveChase. Re-dispatching an unchanged one would reset the
        // chase generator every tick.
        ObjectGuid magmaRingChaseTarget;
        float magmaRingChaseAngle = 0.0f;
    };

    // The breath watchdog's action row (BotSwimPolicy.h BreathWatchStep): the move itself is SurfaceForBreath. It is useful in any
    // movement mode, a stay included: an idle party holding a run point is exactly the case that drowned, and the trigger already
    // gates on the deep water and the breath.
    class SurfaceForBreathAction : public MovementAction
    {
    public:
        SurfaceForBreathAction(PlayerbotAI* ai) : MovementAction(ai, "surface for breath") {}
        bool Execute(Event&) override { return SurfaceForBreath(ai, bot); }
        bool isUseful() override { return true; }
        // A run's revive return hold stops ordinary movement; a bot running out of breath still comes up.
        bool isPossible() override { return ai->CanMove(true); }
    };

    class FleeAction : public MovementAction
    {
    public:
        FleeAction(PlayerbotAI* ai, float distance = sPlayerbotAIConfig.spellDistance, std::string name = "flee") : MovementAction(ai, name), distance(distance) {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;

    private:
        float distance;
    };

    // The "has area debuff" fallback flee (the reactive row below the avoid-aoe
    // step-out). Same movement as "flee"; it alone refuses a tank that holds its
    // boss and a bot covered by a hostile avoidable cloud (the strafe owns it).
    class FleeFromAreaAction : public FleeAction
    {
    public:
        FleeFromAreaAction(PlayerbotAI* ai) : FleeAction(ai, sPlayerbotAIConfig.spellDistance, "flee from area") {}
        virtual bool isUseful() override;
    };

    // Proactive AoE avoidance (donor AvoidAoeAction shape): three sensors —
    // dynobj aura affecting the bot, damaging trap GO in range, trigger NPC
    // in range — then a strafe-first step-out that stays in combat range
    // (melee strafes off the target, ranged strafes inside the cast band).
    // Self-gates via isUseful; the strategy row is a triggerless default.
    class AvoidAoeAction : public MovementAction
    {
    public:
        AvoidAoeAction(PlayerbotAI* ai) : MovementAction(ai, "avoid aoe") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
        virtual bool isPossible() override { return MovementAction::isPossible() && ai->CanMove(); }

    private:
        // How a step-out ended, for the proximity mine's decision log.
        enum class AoeStepOutcome { None, Moved, LastResort };

        bool AvoidAuraWithDynamicObj(float& outRadius, WorldPosition& outCenter);
        bool AvoidDamagingTrap(float& outRadius, WorldPosition& outCenter);
        bool AvoidTriggerNpc(float& outRadius, WorldPosition& outCenter);
        bool StrafeToSafety(const WorldPosition& hazardCenter, float radius, AoeStepOutcome* outcome = nullptr);
        void RecallPetFromHazard(float radius, const WorldPosition& center);
        void LogMineStep(AoeStepOutcome outcome, bool moved);
        void LogMineHold(ObjectGuid const& mine, float dist, float ringYd);

        // Creature aura keep-out (AiPlayerbot.AvoidCreatureAuras): the listed
        // creature that caused the current step-out (empty otherwise), and a
        // short back-off after a keep-out step-out found no landing spot, so
        // the action does not win the reaction pick every tick without moving.
        ObjectGuid keepoutSource;
        CreatureAuraKeepout const* keepoutRow = nullptr; // the row of keepoutSource
        uint32 keepoutNoLandingUntilMs = 0;
        // The hazard this step-out leaves is a proximity mine: its escape must
        // not cut across the mine (a landing on the far side stays inside the
        // detonation range longer than the lead time covers).
        bool hazardIsMine = false;
        // The mine AvoidTriggerNpc chose to leave, so Execute can log the
        // decision it took on it (logging only, never a decision input).
        ObjectGuid hazardMine;
        bool hazardMineArmed = true;
        std::int32_t hazardMineLeftMs = 0;
        std::uint32_t hazardMineLeadMs = 0;
        float hazardMineDist = 0.0f;
        float hazardMineRingYd = 0.0f;
        // One decision line per mine per 2 s (the action is picked again every
        // tick, and a step-out runs over several).
        ObjectGuid mineStepLogMine;
        std::uint32_t mineStepLogMs = 0;
        // Mines a tank in combat held (AvoidTriggerNpc's continue), logged once
        // each: pruned when the mine leaves the trigger list, cleared when the
        // fight ends.
        std::set<ObjectGuid> mineHoldLogged;
    };

    // Steps away from the roaming elite of the "dangerous elite" value.
    class AvoidEliteAction : public MovementAction
    {
    public:
        AvoidEliteAction(PlayerbotAI* ai) : MovementAction(ai, "avoid elite") {}
        virtual bool Execute(Event& event) override;
        virtual bool isPossible() override { return MovementAction::isPossible() && ai->CanMove(); }
    };

    class FleeWithPetAction : public MovementAction
    {
    public:
        FleeWithPetAction(PlayerbotAI* ai) : MovementAction(ai, "flee with pet") {}
        virtual bool Execute(Event& event) override;
    };

    class RunAwayAction : public MovementAction
    {
    public:
        RunAwayAction(PlayerbotAI* ai) : MovementAction(ai, "runaway") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    class MoveToLootAction : public MovementAction
    {
    public:
        MoveToLootAction(PlayerbotAI* ai) : MovementAction(ai, "move to loot") {}
        virtual bool Execute(Event& event) override;

    private:
        // A launched move can still lead nowhere (navmesh path degraded to a direct spline or
        // incomplete path below another floor), so the bounded give-up uses a 3D-progress watchdog.
        bool StuckOnApproach(ObjectGuid guid, float dist3d);

        ai::LootApproachWatchdog approachWatchdog;
    };

    class MoveOutOfEnemyContactAction : public MovementAction
    {
    public:
        MoveOutOfEnemyContactAction(PlayerbotAI* ai) : MovementAction(ai, "move out of enemy contact") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    class SetFacingTargetAction : public Action
    {
    public:
        SetFacingTargetAction(PlayerbotAI* ai) : Action(ai, "set facing") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
        virtual bool isPossible() override;
    };

    class SetBehindTargetAction : public MovementAction
    {
    public:
        SetBehindTargetAction(PlayerbotAI* ai) : MovementAction(ai, "set behind") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
        virtual bool isPossible() override;

    private:
        // Per-target give-up (issue #911): see SetBehindPolicy.h.
        SetBehindStreak streak;
    };

    // Generic rear-flank (mod-playerbots RearFlankAction shape): a melee
    // bot in the mob's frontal arc or tail cone sidesteps to the nearer
    // flank instead of walking straight through the cleave to the exact
    // rear point. Set-behind keeps the final rear point; this owns the
    // approach. Dragon raid geometry untouched (entry-gated, tighter cones).
    class RearFlankAction : public MovementAction
    {
    public:
        RearFlankAction(PlayerbotAI* ai) : MovementAction(ai, "rear flank") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
        virtual bool isPossible() override;
    };

    // Party tank-face uses the nearby held pack, independently of selection.
    // Separate raid tactical actions keep their own positioning rules.
    bool TankFaceAwayNeeded(PlayerbotAI* ai);

    class TankFaceAwayAction : public MovementAction
    {
    public:
        TankFaceAwayAction(PlayerbotAI* ai) : MovementAction(ai, "tank face away") {}
        virtual bool Execute(Event& event) override;
        virtual bool isPossible() override { return MovementAction::isPossible() && ai->CanMove(); }
    private:
        tankface::Memory facingMemory;
    };

    class MoveOutOfCollisionAction : public MovementAction
    {
    public:
        MoveOutOfCollisionAction(PlayerbotAI* ai) : MovementAction(ai, "move out of collision") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    class MoveRandomAction : public MovementAction
    {
    public:
        MoveRandomAction(PlayerbotAI* ai) : MovementAction(ai, "move random") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    class IdleWanderAction : public MovementAction
    {
    public:
        IdleWanderAction(PlayerbotAI* ai) : MovementAction(ai, "idle wander") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    class MoveToAction : public MovementAction, public Qualified
    {
    public:
        MoveToAction(PlayerbotAI* ai, std::string name = "move to") : MovementAction(ai, "name"), Qualified() {}
        virtual bool Execute(Event& event) override;
    };

    class JumpAction : public MovementAction, public Qualified
    {
    public:
        JumpAction(PlayerbotAI* ai) : MovementAction(ai, "jump"), Qualified() {}
        bool Execute(Event& event) override;
        bool isUseful() override;

        static WorldPosition CalculateJumpParameters(const WorldPosition& src, Unit* jumper, float angle, float vSpeed, float hSpeed, float &timeToLand, float &distanceToLand, float &maxHeight, bool &goodLanding, std::vector<WorldPosition> &path, float maxJumpHeight = sPlayerbotAIConfig.jumpHeightLimit);

    private:
        bool DoJump(const WorldPosition& dest, const WorldPosition& highestPoint, float angle, float vSpeed, float hSpeed, float timeToLand, float distanceToLand, float maxHeight, bool goodLanding, bool jumpInPlace, bool jumpBackward, bool showOnly);
        bool JumpTowards(const WorldPosition& src, const WorldPosition& dest, Unit* jumper, float jumpSpeed, bool preSetLanding = false);
        static float CalculateJumpTime(float srcZ, float destZ, float vSpeed, float hSpeed, float distance);
        static float CalculateJumpTime(float z_diff, float vSpeed, bool ascending);

        WorldPosition GetPossibleJumpStartFor(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possiblelanding, Unit* jumper, float &requiredSpeed, float distanceTo, float distanceFrom);
        WorldPosition GetPossibleJumpStartForInRange(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possiblelanding, Unit* jumper, float& requiredSpeed, float distanceTo, float distanceFrom);
        bool CanJumpTo(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possiblelanding, float& jumpAngle, Unit* jumper, float jumpSpeed, float maxDistance = 10.0f);
        bool CanWalkTo(const WorldPosition& src, const WorldPosition& dest, Unit* jumper, float maxDistance = sPlayerbotAIConfig.sightDistance);
        bool IsJumpFasterThanWalking(const WorldPosition& src, const WorldPosition& dest, const WorldPosition& jumpLanding, Unit* jumper, float maxDistance = sPlayerbotAIConfig.sightDistance);

        static bool IsJumpSafe(const WorldPosition& src, const WorldPosition& dest, Unit* jumper);
        static bool CanLand(const WorldPosition& dest, Unit* jumper);
        static bool IsNotMagmaSlime(const WorldPosition& dest, Unit* jumper);
    };
}
