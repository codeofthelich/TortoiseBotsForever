// Slice 10 (H10): which classes may be given the tank role, and which of them may lead a dungeon run. Pure (no core type), so
// forever/tools/test_slice10_roles.cpp runs it standalone; SliceAiFactory.cpp static_asserts the class ids against the core's.
//
// The role bit alone is not a capability: `PlayerbotAI::IsTank` answers from the forced role first (PlayerbotAI.cpp:4337-4341), so a
// tank order on a class the slice gives no tank kit (a shaman: restoration only, D2) used to make `IsTank` true while the bot ran the
// healing kit. The run's start check reads `IsTank` only (run::StartCheck), so it admitted that shaman as the party tank.
#pragma once

#include <cstdint>
#include <vector>

namespace TortoiseBots
{
namespace slice
{
namespace hybrid
{
// The core's class ids for the classes this slice sends to a kit (SharedDefines.h: CLASS_WARRIOR 1, CLASS_PALADIN 2, CLASS_SHAMAN 7,
// CLASS_DRUID 11). Numbers here keep the header core-free; SliceAiFactory.cpp static_asserts them.
enum ClassId : unsigned
{
    ClassWarrior = 1,
    ClassPaladin = 2,
    ClassShaman = 7,
    ClassDruid = 11,
};

// A tank order is honoured by a tank kit: the warrior's protection kit, the bear (a druid ordered to tank) and the protection paladin.
inline bool CanTakeTankOrder(unsigned classId)
{
    return classId == ClassWarrior || classId == ClassDruid || classId == ClassPaladin;
}

// A tank role is a tank only where the class has a tank kit. `PlayerbotAI::IsTank` answers from the forced role bit first
// (PlayerbotAI.cpp:4337-4341), so a bit left on a class with no tank kit (a restoration shaman: D2) would otherwise make every run
// read of that member - its tank/damage split, its threat victim, its pull-hold anchor - answer "tank". The run facts, the party orders
// and the pull orders ask this, never the bit alone.
inline bool CountsAsTank(unsigned classId, bool roleSaysTank)
{
    return roleSaysTank && CanTakeTankOrder(classId);
}

// What `.tb role ... tank` must do for a class with no tank kit: refuse, and clear a tank bit already on the bot. `storedTank` and
// `aiTank` are the two reads PlayerbotAI::IsTank makes before its kit (the player-wide stored role, then the bot's own forced role), so
// a bit left by an older build, `.bot role` or the dungeon finder cannot survive the refusal.
struct TankOrderStep
{
    bool refuse;
    bool clearStored;
    bool clearAi;
};

inline TankOrderStep PlanTankOrder(unsigned classId, bool tankOrder, bool storedTank, bool aiTank)
{
    if (!tankOrder || CanTakeTankOrder(classId))
        return TankOrderStep{ false, false, false };
    return TankOrderStep{ true, storedTank, aiTank };
}

// A warrior's shield alone is the STARTER tank's read: Defensive Stance (71) is a level-10 skill, and from the level a
// warrior learns it the stance is what reads as a tank. Without this a shield left in the off hand by an ordered tank
// role kept the warrior a tank after `.tb role <bot> none` cleared the role (the tank kit also left the stance up, which
// a lasting release drops). A levelling warrior with a shield and no stance yet still counts.
constexpr unsigned kDefensiveStanceLevel = 10;
inline bool WarriorShieldIsTankSignal(unsigned level) { return level < kDefensiveStanceLevel; }

// A run's lead tank: the warrior tank, the bear druid and the protection paladin. The caller tests the tank role first (the run reads
// `PlayerbotAI::IsTank` for the warrior and the druid the same way); the tank role picks the class's tanking tree, and the paladin's
// protection kit taunts with Judgement while Seal of Fury is up (Judgement of Fury). The talents are not read here: a tank role with
// no ordered spec plays the protection kit whatever the points say, and an ordered non-protection spec fails the start's `pull` kit
// test instead of passing on the class alone. Every other class has no tank kit at all.
inline bool CanLeadRun(unsigned classId)
{
    return classId == ClassWarrior || classId == ClassDruid || classId == ClassPaladin;
}

enum RoleMask : std::uint8_t
{
    RoleNone = 0,
    RoleTank = 1,
    RoleHealer = 2,
    RoleDps = 4,
};

struct GroupMemberRoleInfo
{
    std::uint64_t guid = 0;
    unsigned classId = 0;
    std::uint8_t forcedRole = RoleNone;
    bool lfgTank = false;
    bool lfgHealer = false;
    bool lfgDps = false;
    bool tankSignal = false;
    bool canHeal = false;
    std::uint8_t defaultRole = RoleNone;
    bool talentTank = false;   // the spent talents alone pick a tank tree (never a stored forced tab)
};

// Righteous Fury (25780) belongs to the paladin's protection kit alone (tab 1): it is the tank's threat buff, a holy (0) or retribution (2)
// kit never casts it, and one already up under another kit still generates threat and reads the bot as the party's substitute tank (issue
// #1029). The decision is taken on the kit the engine plays after a role or spec write, never on the role or the written tab alone: a role a
// run or a group fill sets for a while, a `.tb spec` write (which sets no role) and a cleared spec all pick their kit through the role and
// the talents. Every other class has no such aura.
inline bool PaladinKitDropsRighteousFury(unsigned classId, int kitSpecTab)
{
    return classId == ClassPaladin && kitSpecTab != 1;
}

// Whether the active role is the bot's own (PlayerbotAIStorage's lasting role: a `.tb role` / `.bot role` order, or the role it was hired
// with), the only kind that may change how its forced tank spec resolves. The forced role also holds the roles a run, the dungeon finder or a
// group fill sets for a while (SetBotRole, RestoreBotRole, TbOrdersApi.h) and those leave the lasting role as it is, so a protection tank
// demoted for one run keeps its protection kit, with the talents and gear behind it (issue #1029).
inline bool RoleIsOwnOrder(std::uint8_t role, std::uint8_t lastingRole)
{
    return role != RoleNone && role == lastingRole;
}

inline std::uint8_t DefaultClassRole(unsigned classId)
{
    switch (classId)
    {
        case 2 /*paladin*/:
        case 5 /*priest*/:
        case 7 /*shaman*/:
        case 11 /*druid*/:
            return RoleHealer;
        default:
            return RoleDps;
    }
}

inline bool HasOtherHealer(std::vector<GroupMemberRoleInfo> const& members, std::uint64_t excludeGuid)
{
    for (GroupMemberRoleInfo const& m : members)
    {
        if (m.guid == excludeGuid)
            continue;
        bool const isHealer = m.forcedRole == RoleHealer ||
            (m.forcedRole == RoleNone && (m.lfgHealer || (m.canHeal && !m.lfgDps && (m.defaultRole == RoleNone || m.defaultRole == RoleHealer))));
        if (isHealer)
            return true;
    }
    return false;
}

// When a party has no warrior tank and no explicit/LFG tank, a paladin or druid
// takes the tank role if the group has at least 2 members and another healer
// (preferring one who already shows Righteous Fury / Bear Form).
//
// A signal alone is a substitute tank only where a real tank stands behind it (issue #1029): with AiPlayerbot.SubstituteTank off, a
// paladin's Righteous Fury counts only when the paladin is a talented tank, read from the SPENT TALENTS alone (`talentTank`): a
// protection pin stored by a role or spec order does not make a retribution or holy paladin the party tank (#5 follow-up). A
// retribution or holy paladin that happens to wear the aura (a stale buff, a kit from an older build) is not the party tank; with the
// key on, the substitute pick is unchanged. A druid's talents are damage even with feral points (the feral tab also holds the cat),
// so Bear Form itself is its tank talent and its signal keeps counting with the key off.
inline std::uint64_t PickSubstituteTankGuid(std::vector<GroupMemberRoleInfo> const& members, bool allowSubstitute)
{
    if (members.size() < 2)
        return 0;

    for (GroupMemberRoleInfo const& m : members)
    {
        if (m.forcedRole == RoleTank)
            return 0;
        if (m.forcedRole == RoleNone && m.lfgTank && CanTakeTankOrder(m.classId))
            return 0;
    }
    for (GroupMemberRoleInfo const& m : members)
        if (m.classId == ClassWarrior && m.forcedRole == RoleNone && !m.lfgHealer && !m.lfgDps && m.tankSignal)
            return 0;

    std::uint64_t signalCandidate = 0;
    for (GroupMemberRoleInfo const& m : members)
    {
        bool const talentedTank = m.talentTank || m.classId == ClassDruid;
        if ((m.classId == ClassPaladin || m.classId == ClassDruid) &&
            m.forcedRole == RoleNone && !m.lfgHealer && !m.lfgDps && m.tankSignal &&
            HasOtherHealer(members, m.guid) &&
            (allowSubstitute || talentedTank))
        {
            if (signalCandidate == 0 || m.guid < signalCandidate)
                signalCandidate = m.guid;
        }
    }
    if (signalCandidate != 0)
        return signalCandidate;

    if (!allowSubstitute)
        return 0;

    std::uint64_t bestCandidate = 0;
    unsigned bestOrder = 99;
    for (GroupMemberRoleInfo const& m : members)
    {
        if ((m.classId != ClassPaladin && m.classId != ClassDruid) ||
            m.forcedRole != RoleNone || m.lfgHealer || m.lfgDps)
            continue;
        unsigned const order = m.classId == ClassPaladin ? 0u : 1u;
        if (bestCandidate == 0 || order < bestOrder || (order == bestOrder && m.guid < bestCandidate))
        {
            bestCandidate = m.guid;
            bestOrder = order;
        }
    }
    if (bestCandidate == 0)
        return 0;

    return HasOtherHealer(members, bestCandidate) ? bestCandidate : 0;
}

inline std::uint8_t ResolveGroupRole(GroupMemberRoleInfo const& self,
                                     std::vector<GroupMemberRoleInfo> const& members,
                                     bool allowSubstitute)
{
    if (self.forcedRole != RoleNone)
        return self.forcedRole;
    if (self.lfgTank && CanTakeTankOrder(self.classId))
        return RoleTank;
    if (self.lfgHealer && self.canHeal)
        return RoleHealer;
    if (self.lfgDps)
        return RoleDps;
    if (self.tankSignal && self.classId == ClassWarrior)
        return RoleTank;
    if (PickSubstituteTankGuid(members, allowSubstitute) == self.guid && self.guid != 0)
        return RoleTank;
    return self.defaultRole != RoleNone ? self.defaultRole : DefaultClassRole(self.classId);
}
}
}
}
