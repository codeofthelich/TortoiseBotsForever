// Standalone policy test for ai/playerbot/policy/travel/MountFollowPolicy.h
// (mount-cast loop fix for followers and paladin summoned mounts).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_mount_follow_policy.cpp -o /tmp/test_mount_follow_policy
//   /tmp/test_mount_follow_policy

#include "../ai/playerbot/policy/travel/MountFollowPolicy.h"

#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestFollowMountedLeaderStaysMounted()
{
    ai::MountFollowFacts f;
    f.hasFollowOrWander = true;
    f.hasLeader = true;
    f.leaderMounted = true;

    // Unmounted follower mounts once to match mounted leader.
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::Mount);

    // Mid-cast follower does not queue another mount cast.
    f.botCastingNonMelee = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::None);

    // Mounted follower passing ambient RPG/travel targets stays mounted.
    f.botCastingNonMelee = false;
    f.botMounted = true;
    f.nearRpgTarget = true;
    f.travelWorking = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::Mount);
}

static void TestDismountReasonsAndNoFallThrough()
{
    // Near dismounted leader: mounted bot dismounts; unmounted bot stays on foot
    // and never falls through to safe-place or RPG pre-mounting.
    ai::MountFollowFacts f;
    f.hasFollowOrWander = true;
    f.hasLeader = true;
    f.leaderMounted = false;
    f.farFromLeader = false;
    f.safePlacePreMount = true;
    f.farRpgTarget = true;
    f.travelTravelingCanMount = true;

    f.botMounted = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::Dismount);

    f.botMounted = false;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::None);

    // Indoors or mount-restricted: dismounts if mounted, never mounts on foot.
    f.leaderMounted = true;
    f.indoorsOrRestricted = true;
    f.botMounted = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::Dismount);
    f.botMounted = false;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::None);

    // Combat attack reach: dismounts if mounted, never falls through on foot.
    f.indoorsOrRestricted = false;
    f.canAttackTarget = true;
    f.botMounted = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::Dismount);
    f.botMounted = false;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::None);

    // Near guard/stay/gather/rpg/travel-working without a mounted leader: no fall-through.
    ai::MountFollowFacts g;
    g.safePlacePreMount = true;
    g.nearRpgTarget = true;
    g.botMounted = true;
    CHECK(ai::DecideMountState(g) == ai::MountActionVerdict::Dismount);
    g.botMounted = false;
    CHECK(ai::DecideMountState(g) == ai::MountActionVerdict::None);
}

static void TestFarFromLeaderAndCombat()
{
    ai::MountFollowFacts f;
    f.hasFollowOrWander = true;
    f.hasLeader = true;
    f.leaderMounted = false;
    f.farFromLeader = true;

    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::Mount);

    // In combat while far from leader: do not try to start a combat-blocked mount cast.
    f.botInCombat = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::None);

    // In combat with mounted leader and no attackers: neither mount nor drop current mount.
    f.leaderMounted = true;
    f.botMounted = true;
    CHECK(ai::DecideMountState(f) == ai::MountActionVerdict::None);
}

static void TestDecideMountCandidate()
{
    // Unmounted paladin picks Summon Warhorse (60% -> 59).
    CHECK(ai::DecideMountCandidate(false, false, 0, 59) == ai::MountCastDecision::Cast);

    // Already mounted on Summon Warhorse: never re-casts, even if speed reads 0.
    CHECK(ai::DecideMountCandidate(true, true, 59, 59) == ai::MountCastDecision::None);
    CHECK(ai::DecideMountCandidate(true, true, 0, 59) == ai::MountCastDecision::None);

    // Mounted on slower mount, faster mount available: dismounts first.
    CHECK(ai::DecideMountCandidate(true, false, 59, 99) == ai::MountCastDecision::DismountFirst);
    CHECK(ai::DecideMountCandidate(true, false, 0, 59) == ai::MountCastDecision::DismountFirst);

    // Unusable 0-speed mount when on foot: no cast.
    CHECK(ai::DecideMountCandidate(false, false, 0, 0) == ai::MountCastDecision::None);
}

static void TestFollowYieldsAndBuffDefer()
{
    CHECK(ai::FollowYieldsToMountCast(true, true));
    CHECK(!ai::FollowYieldsToMountCast(true, false));
    CHECK(!ai::FollowYieldsToMountCast(false, true));
    CHECK(!ai::FollowYieldsToMountCast(false, false));

    // Mounted follower riding behind a mounted, moving leader defers routine buffs.
    CHECK(ai::DeferBuffWhileMounted(false, true, false, true, true, true));
    // Stopped party allows buffs.
    CHECK(!ai::DeferBuffWhileMounted(false, true, false, true, true, false));
    // Traveling bot defers buffs; combat or unmounted never defers.
    CHECK(ai::DeferBuffWhileMounted(false, true, true, false, false, false));
    CHECK(!ai::DeferBuffWhileMounted(true, true, true, true, true, true));
    CHECK(!ai::DeferBuffWhileMounted(false, false, true, true, true, true));
}

int main()
{
    std::printf("Starting mount-follow policy tests...\n");
    TestFollowMountedLeaderStaysMounted();
    std::printf("  [PASS] mounted follower stays mounted\n");
    TestDismountReasonsAndNoFallThrough();
    std::printf("  [PASS] dismount reasons and no fall-through\n");
    TestFarFromLeaderAndCombat();
    std::printf("  [PASS] far from leader and combat gates\n");
    TestDecideMountCandidate();
    std::printf("  [PASS] mount candidate decisions\n");
    TestFollowYieldsAndBuffDefer();
    std::printf("  [PASS] follow yields to mount cast and buff defer\n");
    std::printf("All mount-follow policy checks PASSED (%d assertions)!\n", checks);
    return 0;
}
