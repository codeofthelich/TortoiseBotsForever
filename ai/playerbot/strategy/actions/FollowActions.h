#pragma once
#include "playerbot/PlayerbotAI.h"

#include "playerbot/strategy/Action.h"
#include "MovementActions.h"
#include "playerbot/OpenFollowStepPolicy.h"
#include "playerbot/DungeonFollowStallPolicy.h"
#include "playerbot/FollowTrailPolicy.h"

namespace ai
{
	class FollowAction : public MovementAction {
	public:
		FollowAction(PlayerbotAI* ai, std::string name = "follow") : MovementAction(ai, name) {}
		virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
        virtual bool CanDeadFollow(Unit* target);

    private:
        // Lead-trail catch-up (AiPlayerbot.RaidFollowWedge): a far follower
        // walks the leader's recorded positions (PlayerbotAI::GetLeadTrail)
        // instead of cutting at its slot.
        bool WalkLeadTrail(Unit* followTarget, bool& moved);

        // The player's own way where the navmesh has no route (AiPlayerbot.FollowOwnerSteps): PlayerbotAI::UpdateOwnerSteps
        // starts the walk; this runs it, a step at a time, and makes his jumps (OwnerTrailPolicy.h).
        bool FollowOwnerSteps(Unit* followTarget, bool& moved);

        // Dungeon "hold before a pack" follow (AiPlayerbot.DungeonFollowHoldBeforePacks).
        bool UseHoldBeforePacks(Unit* followTarget);
        bool FollowHoldingBeforePacks(Unit* followTarget, bool& moved);

        // Dungeon rescue of a core follow that stands still (DungeonFollowStallPolicy.h).
        bool ObserveDungeonFollowStall(Unit* followTarget);
        bool RescueStalledDungeonFollow(Unit* followTarget, bool& moved);
        bool ArmFarDungeonFollowRescue(Unit* followTarget);
        // Stair span the mesh does not link (OpenFollowStepPolicy.h dungeon step).
        bool StepUpToLeaderInDungeon(Unit* followTarget, bool& moved);
        DungeonFollowStallWatch followStallWatch;
        uint32 dungeonStepCheckedMs = 0;
        // Open-world rescue of a core follow that stands still on a navmesh
        // gap (OpenFollowStepPolicy.h): short straight steps toward a seen
        // leader on the same floor. The dungeon rescue above owns instances.
        bool ObserveOpenFollowStall(Unit* followTarget);
        bool RescueStalledOpenFollow(Unit* followTarget, bool& moved);
        DungeonFollowStallWatch openFollowStallWatch;
        ai::OpenFollowStepHeadway openFollowStepHeadway;

        bool holdGateOpen = false;      // gate state, for the 30/25 yd hysteresis
        bool holdFollowActive = false;  // Execute ran the walk (reset the wait on leaving)
        bool holdStanding = false;      // standing at a hold point, nothing left to walk
        ObjectGuid holdToldPack;
        time_t holdToldAt = 0;
	};

	class StopFollowAction : public MovementAction {
	public:
		StopFollowAction(PlayerbotAI* ai, std::string name = "stop follow") : MovementAction(ai, name) {}
		virtual bool Execute(Event& event) override { ai->StopMoving(); return true; }
        virtual bool isUseful() override;
	};

    // Walks an idle bot onto its own formation slot ("formation station"
    // trigger). The core follow only keeps a distance, so a bot already
    // close to its master never moves to a new slot; like mod-playerbots
    // FollowAction, go to the slot point itself.
    class FormationStationAction : public MovementAction {
    public:
        FormationStationAction(PlayerbotAI* ai) : MovementAction(ai, "formation station") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

    // In the combat state with no pickable target while the master, group
    // leader or a tank is fighting on the same map and instance: walk the
    // navmesh toward that fight until a target becomes valid. Stay, hold
    // (passive) and passive orders never move.
    class ReachLeaderFightAction : public MovementAction {
    public:
        ReachLeaderFightAction(PlayerbotAI* ai) : MovementAction(ai, "reach leader") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;

    private:
        Unit* FindAnchor(bool hasTarget);
    };

    class FleeToMasterAction : public FollowAction {
    public:
        FleeToMasterAction(PlayerbotAI* ai) : FollowAction(ai, "flee to master") {}

        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

}
