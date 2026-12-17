#pragma once
#include "playerbot/PlayerbotAI.h"
#include "MovementActions.h"

namespace ai
{
    // The world_safe_locs id of the door a managed bot released inside a dungeon
    // revives at, nearest its corpse (CorpseEntrancePolicy.h RepopEntranceRules,
    // validated maps only). 0: no answer, the core keeps its own entrance.
    uint32 PickRepopEntrance(Player* bot, uint32 dungeonMapId, float corpseX, float corpseY, float corpseZ);

    // The map's first entrance trigger (areatrigger_teleport into the bot's dungeon map) as a world_safe_locs id, when the
    // instance script has no entrance of its own (a fresh instance: Map.cpp only restores one from a saved lock). 0 when the
    // instance has its own entrance, has no script, or no trigger leads in (#1272).
    uint32 MapEntranceFallbackDoor(Player* bot);

	class ReviveFromCorpseAction : public MovementAction
    {
	public:
		ReviveFromCorpseAction(PlayerbotAI* ai) : MovementAction(ai, "revive from corpse") {}
        virtual bool Execute(Event& event) override;
    };

    class FindCorpseAction : public MovementAction
    {
    public:
        FindCorpseAction(PlayerbotAI* ai) : MovementAction(ai, "find corpse") {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    };

	class SpiritHealerAction : public MovementAction
    {
	public:
	    SpiritHealerAction(PlayerbotAI* ai, std::string name = "spirit healer") : MovementAction(ai,name) {}
        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
    private:
        bool ShouldApplyResurrectionSickness();
    };
}
