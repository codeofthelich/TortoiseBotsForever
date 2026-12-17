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

    std::cout << "All leader fight join policy tests passed.\n";
    return 0;
}
