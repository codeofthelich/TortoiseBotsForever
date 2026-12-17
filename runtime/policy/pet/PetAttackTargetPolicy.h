#pragma once

// Which unit a hunter's or warlock's pet attacks right now. The pet's own attack target was read only from the
// master's "current target": a master who is walking to a stand point or holding one (out of range or without line
// of sight at that moment) drops its current target, so the pet stood idle even though the tank was fighting
// (#1288). The pet now falls back to the master's own target and then to the group tank's target.

#include <cstdint>

namespace TortoiseBots
{
namespace pet
{
    enum class PetAttackTargetPick : std::uint8_t
    {
        None = 0,
        CurrentTarget,
        MasterVictim,
        MasterSelected,
        TankVictim,
        TankSelected,
    };

    struct PetAttackTargetFacts
    {
        bool currentTargetUsable = false;   // the master's current target (already validated by the caller)
        bool masterVictimUsable = false;    // the master's melee/swing victim
        bool masterSelectedUsable = false;  // the master's selected hostile target
        bool tankVictimUsable = false;      // the group tank's victim
        bool tankSelectedUsable = false;    // the group tank's selected hostile target
    };

    // Priority: the master's current target first (the old path, unchanged), then the master's own fight target,
    // then the tank's target. The master's movement or stand hold is not an input: the pet engages in all of them.
    inline PetAttackTargetPick PickPetAttackTarget(PetAttackTargetFacts const& facts)
    {
        if (facts.currentTargetUsable)
            return PetAttackTargetPick::CurrentTarget;
        if (facts.masterVictimUsable)
            return PetAttackTargetPick::MasterVictim;
        if (facts.masterSelectedUsable)
            return PetAttackTargetPick::MasterSelected;
        if (facts.tankVictimUsable)
            return PetAttackTargetPick::TankVictim;
        if (facts.tankSelectedUsable)
            return PetAttackTargetPick::TankSelected;
        return PetAttackTargetPick::None;
    }
}
}
