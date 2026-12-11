// Name-level entries for the headers of the slice (slice 1, round R3). Included from forever-compat-shim.h.
//
// Only entries that need no change in a shared file: a constant, a type, a member name or a call shape a macro can carry.
// Every entry says which question it answers and where both cores define it (T = the Turtle core (`tortoise-wow`)
// src/game, F = the pinned ForeverCore src/server/game).
// Where the two cores answer the same question with different numbers the entry says so.
#pragma once

// ---------------------------------------------------------------------------------------------------------------
// Unit state flags. The Turtle names (UNIT_STAT_*) are single bits of one persistent-state word (T Objects/UnitDefines.h
// :308-379); ForeverCore keeps the same facts as UNIT_STATE_* bits (F Entities/Unit/Unit.h:285-331). The numbers differ, so
// each Turtle bit is the ForeverCore bit of the same fact and every Turtle mask is the same union of those facts. The bot
// only hands them to HasUnitState / ClearUnitState, which take the core's own words.
//   ROOT, STUNNED, CONFUSED, FLEEING, CHASE, FOLLOW, POSSESSED: the same state (a root/stun aura, a confused/flee/chase/
//   follow movement generator active, a possession aura)
//   TAXI_FLIGHT <-> IN_FLIGHT (F: "player is in flight mode", T: "player is in flight mode")
//   FEIGN_DEATH <-> DIED (F: "player has fake death aura", T: Unit::SetFeignDeath)
// ---------------------------------------------------------------------------------------------------------------
enum TbLegacyUnitState : uint32
{
    // T :367-370: ROOT | STUNNED | TAXI_FLIGHT | CONFUSED | FLEEING
    UNIT_STAT_NO_FREE_MOVE                  = UNIT_STATE_ROOT | UNIT_STATE_STUNNED | UNIT_STATE_IN_FLIGHT | UNIT_STATE_CONFUSED | UNIT_STATE_FLEEING,
    // T :372-379: (STUNNED | FEIGN_DEATH | CONFUSED | FLEEING) | (FLEEING | POSSESSED)
    UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL = UNIT_STATE_STUNNED | UNIT_STATE_DIED | UNIT_STATE_CONFUSED | UNIT_STATE_FLEEING | UNIT_STATE_POSSESSED,
};

// Counts the bot uses as array sizes (T SharedDefines.h:55 "max+1 for player race", :1245). The arrays are indexed by the
// vanilla ids the configuration and the class tables name; ForeverCore has no constant of either name.
#define MAX_RACES 11
#define MAX_SKILL_TYPE 763

// cmangos's console progress bar. The Turtle shim has it as a class that does nothing (ai/cmangos-compat-shim.h:175-185,
// there is no bar on that core either); same here.
class BarGoLink
{
public:
    BarGoLink() {}
    template<typename T> BarGoLink(T /*total*/) {}
    void step() {}
    void Step() {}
    static void SetOutputState(bool /*state*/) {}
};

// First Aid, the skill line 129 on both cores (T SharedDefines.h; F has no name for it in its SkillType enum, but its own
// Player.cpp:9090 says "First Aid 129" for the same line).
inline constexpr uint32 SKILL_FIRST_AID = 129;

// Resurrection Sickness: T SharedDefines.h:1342 constexpr 15007; F has no name for it (the number is the Classic spell, checked live with `.tb spell 15007`
// in the R3 boot). Read by CanFightEqualValue (MaintenanceValues.h), which only decides whether the bot may take an equal-level fight.
inline constexpr uint32 SPELL_ID_PASSIVE_RESURRECTION_SICKNESS = 15007;

// AreaTableEntry's team bits: T `AreaTableEntry::Team`, F `FactionGroupMask` (the same 2 and 4 bits,
// TbCompat_C.h AreaTeamCompat). The names are the legacy ones the bot prints.
#ifndef FACTION_GROUP_MASK_ALLIANCE
#define FACTION_GROUP_MASK_ALLIANCE 0x4
#endif
#ifndef FACTION_GROUP_MASK_HORDE
#define FACTION_GROUP_MASK_HORDE 0x2
#endif
