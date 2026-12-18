#include "../ai/playerbot/policy/combat/LeaderFightJoinPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::GroupMemberAttackersInRange;
using ai::GroupMemberAttackersRange;
using ai::HealTargetPickRange;
using ai::LeaderFightAnchorEligible;
using ai::LeaderFightApproachWanted;
using ai::LeaderFightJoinAllowed;

int main()
{
    std::cout << "Starting TortoiseBots leader fight join policy tests...\n";

    // Player orders: stay / hold / passive always win over joining a fight.
    CHECK(LeaderFightJoinAllowed(false, false));
    CHECK(!LeaderFightJoinAllowed(true, false));
    CHECK(!LeaderFightJoinAllowed(false, true));
    CHECK(!LeaderFightJoinAllowed(true, true));
    std::cout << "  [PASS] stay and passive orders forbid joining\n";

    // Leader/master/tank in combat: attackers count out to ReactDistance,
    // not only SightDistance, on the same map and instance.
    const float sight = 60.0f, react = 150.0f;
    CHECK(GroupMemberAttackersRange(true, true, true, true, sight, react) == react);
    CHECK(GroupMemberAttackersInRange(true, 80.0f, true, true, true, sight, react));
    CHECK(GroupMemberAttackersInRange(true, 150.0f, true, true, true, sight, react));
    CHECK(!GroupMemberAttackersInRange(true, 150.1f, true, true, true, sight, react));
    // A regular member, or a leader not in combat, keeps the sight gate.
    CHECK(!GroupMemberAttackersInRange(true, 80.0f, false, true, true, sight, react));
    CHECK(!GroupMemberAttackersInRange(true, 80.0f, true, false, true, sight, react));
    // Another map or instance never counts.
    CHECK(!GroupMemberAttackersInRange(false, 10.0f, true, true, true, sight, react));
    CHECK(GroupMemberAttackersRange(false, true, true, true, sight, react) == 0.0f);
    // Stay/passive order: no extended range, base sight still works.
    CHECK(!GroupMemberAttackersInRange(true, 80.0f, true, true, false, sight, react));
    CHECK(GroupMemberAttackersInRange(true, 50.0f, true, true, false, sight, react));
    // A lower configured ReactDistance never shrinks the sight gate.
    CHECK(GroupMemberAttackersRange(true, true, true, true, sight, 30.0f) == sight);
    std::cout << "  [PASS] attackers range: ReactDistance for a fighting leader/master/tank\n";

    // Healer target pick: the tank in combat may be picked out to
    // ReactDistance so "reach party member to heal" can close the gap.
    CHECK(HealTargetPickRange(60.0f, react, true, true, true, true) == react);
    CHECK(HealTargetPickRange(60.0f, react, true, true, true, false) == 60.0f);   // stay/passive
    CHECK(HealTargetPickRange(60.0f, react, true, true, false, true) == 60.0f);   // not in combat
    CHECK(HealTargetPickRange(60.0f, react, true, false, true, true) == 60.0f);   // not leader/tank
    CHECK(HealTargetPickRange(60.0f, react, false, true, true, true) == 60.0f);   // other instance
    CHECK(HealTargetPickRange(60.0f, 50.0f, true, true, true, true) == 60.0f);    // never narrows the envelope
    std::cout << "  [PASS] heal target pick: tank in combat up to ReactDistance\n";

    // In-combat approach: a targetless party bot walks toward a fighting
    // master/leader/tank within ReactDistance, but never under stay/passive.
    CHECK(LeaderFightAnchorEligible(true, false, true, true, false, true, true));
    CHECK(!LeaderFightAnchorEligible(false, false, true, true, false, true, true));   // not leader/master/tank
    CHECK(!LeaderFightAnchorEligible(true, true, true, true, false, true, true));     // self
    CHECK(!LeaderFightAnchorEligible(true, false, false, true, false, true, true));   // dead
    CHECK(!LeaderFightAnchorEligible(true, false, true, false, false, true, true));   // not in world
    CHECK(!LeaderFightAnchorEligible(true, false, true, true, true, true, true));     // teleporting
    CHECK(!LeaderFightAnchorEligible(true, false, true, true, false, false, true));   // not fighting
    CHECK(!LeaderFightAnchorEligible(true, false, true, true, false, true, false));   // other map/instance
    std::cout << "  [PASS] approach anchor eligibility\n";

    CHECK(LeaderFightApproachWanted(true, true, false, true, true, true, 50.0f, react));
    CHECK(LeaderFightApproachWanted(true, true, false, true, true, true, 150.0f, react));
    CHECK(!LeaderFightApproachWanted(true, true, false, true, true, true, 5.0f, react));      // at stop distance
    CHECK(!LeaderFightApproachWanted(true, true, false, true, true, true, 150.1f, react));    // beyond ReactDistance
    CHECK(!LeaderFightApproachWanted(true, true, true, true, true, true, 50.0f, react));      // has target
    CHECK(!LeaderFightApproachWanted(true, true, false, false, true, true, 50.0f, react));    // stay/passive
    CHECK(!LeaderFightApproachWanted(false, true, false, true, true, true, 50.0f, react));    // non-combat state
    CHECK(!LeaderFightApproachWanted(true, false, false, true, true, true, 50.0f, react));    // dead
    CHECK(!LeaderFightApproachWanted(true, true, false, true, false, true, 50.0f, react));    // anchor not fighting
    CHECK(!LeaderFightApproachWanted(true, true, false, true, true, false, 50.0f, react));    // other map/instance
    CHECK(!LeaderFightApproachWanted(true, true, false, true, true, true, -1.0f, react));     // invalid distance
    std::cout << "  [PASS] in-combat approach wanted only for a targetless bot joining a nearby fight\n";

    std::cout << "All leader fight join policy tests passed.\n";
    return 0;
}
