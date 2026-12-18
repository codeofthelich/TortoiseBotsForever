#pragma once

// The automatic gathering sweep: whether a herb, ore or skinnable node the bot passes goes onto
// its loot list. Every bot carries the `gather` strategy in its non-combat kit (the loot strategy
// then walks to what the list holds and opens it), so the sweep is what turns "a node is in sight"
// into "the bot walks over and harvests it".
//
// The facts are filled by the action (LootObjectStack's own checks decide the profession rank and
// the tool, so a bot without either never gets a node on the list). Core-free so
// tools/test_gather_loot_policy.cpp checks the decision alone.

namespace ai
{
    enum class GatherLootVerdict : unsigned char
    {
        Queue,       // the node goes on the loot list
        NotGathering, // no node there at all, or one whose lock asks for no gathering skill
        OutOfSight,  // line of sight is blocked
        NotPossible, // the profession rank or the tool the node needs is missing
        OutOfReach,  // beyond the distance the bot may wander for a node
        Blocked,     // a hostile stands on the node
        BagsFull     // no free bag room and nothing on the node the bot may take anyway
    };

    struct GatherLootFacts
    {
        bool found = false;          // a lootable world object stands at the guid
        bool skillLock = false;      // its lock asks for a gathering skill (a herb, an ore, a skinnable corpse)
        bool visible = true;         // line of sight to it
        bool canGather = true;       // LootObject::IsLootPossible: the skill, the rank and the tool
        bool withinReach = true;     // inside the kit's gathering distance
        bool blockedByHostile = false;
        bool bagSpaceFree = true;    // a free bag slot, or loot the bot may take regardless
    };

    // A lock's key item stops the bot only when it is the lock's sole way in: lock rows are alternatives
    // (Spell::CanOpenLock), so a node with a gathering-skill row opens by the skill without the item (#1261).
    inline bool LockKeyItemBlocks(bool needsKeyItem, bool hasKeyItem, bool hasSkillRow)
    {
        return needsKeyItem && !hasKeyItem && !hasSkillRow;
    }

    inline GatherLootVerdict DecideGatherLoot(GatherLootFacts const& facts)
    {
        if (!facts.found || !facts.skillLock)
            return GatherLootVerdict::NotGathering;
        if (!facts.visible)
            return GatherLootVerdict::OutOfSight;
        if (!facts.canGather)
            return GatherLootVerdict::NotPossible;
        if (!facts.withinReach)
            return GatherLootVerdict::OutOfReach;
        if (facts.blockedByHostile)
            return GatherLootVerdict::Blocked;
        if (!facts.bagSpaceFree)
            return GatherLootVerdict::BagsFull;
        return GatherLootVerdict::Queue;
    }
}
