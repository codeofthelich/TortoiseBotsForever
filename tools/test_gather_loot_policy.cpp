// The automatic gathering sweep (ai/playerbot/policy/loot/GatherLootPolicy.h): a herb or ore node
// the bot passes goes on its loot list, and the loot strategy walks over and harvests it. A bot
// without the profession rank or the tool leaves it alone, as does one that is out of reach, a
// companion inside a dungeon (that rule lives in the action, TravelInstancePolicy.h) and a bot
// whose bags would not take the loot.
//
//   g++ -std=c++17 -Wall -Wextra tools/test_gather_loot_policy.cpp -o /tmp/test_gather_loot_policy
//   /tmp/test_gather_loot_policy

#include "../ai/playerbot/policy/loot/GatherLootPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } \
} while (0)

// A herb or ore node in sight, with the profession and the tool, inside reach and with room in the bags.
static GatherLootFacts NearbyNode()
{
    GatherLootFacts facts;
    facts.found = true;
    facts.skillLock = true;
    return facts;
}

static void TestNearbyNodeIsQueued()
{
    CHECK(DecideGatherLoot(NearbyNode()) == GatherLootVerdict::Queue);
}

static void TestNoNodeOrNoSkillIsNotGathering()
{
    GatherLootFacts nothing;
    CHECK(DecideGatherLoot(nothing) == GatherLootVerdict::NotGathering);

    // A corpse, a chest or a plain prop: LootObject reports no gathering skill for it.
    GatherLootFacts plainProp = nothing;
    plainProp.found = true;
    CHECK(DecideGatherLoot(plainProp) == GatherLootVerdict::NotGathering);
}

static void TestMissingProfessionOrToolLeavesTheNodeAlone()
{
    GatherLootFacts noProfession = NearbyNode();
    noProfession.canGather = false;   // no gathering skill, too low a rank, or no pick / knife
    CHECK(DecideGatherLoot(noProfession) == GatherLootVerdict::NotPossible);
}

static void TestOutOfSightAndOutOfReachAreRefused()
{
    GatherLootFacts hidden = NearbyNode();
    hidden.visible = false;
    CHECK(DecideGatherLoot(hidden) == GatherLootVerdict::OutOfSight);

    GatherLootFacts far = NearbyNode();
    far.withinReach = false;
    CHECK(DecideGatherLoot(far) == GatherLootVerdict::OutOfReach);
}

static void TestHostileAndBagsRefuseLast()
{
    GatherLootFacts guarded = NearbyNode();
    guarded.blockedByHostile = true;
    CHECK(DecideGatherLoot(guarded) == GatherLootVerdict::Blocked);

    GatherLootFacts full = NearbyNode();
    full.bagSpaceFree = false;
    CHECK(DecideGatherLoot(full) == GatherLootVerdict::BagsFull);

    // The profession outranks the bag: a bot that could not harvest the node never reports the bags.
    GatherLootFacts both = NearbyNode();
    both.canGather = false;
    both.bagSpaceFree = false;
    CHECK(DecideGatherLoot(both) == GatherLootVerdict::NotPossible);
}

// #1261: lock rows are alternatives; a key item blocks only a lock with no gathering-skill row.
static void TestKeyItemIsAnAlternativeToTheSkill()
{
    CHECK(!ai::LockKeyItemBlocks(true, false, true));  // ore node: item row + mining row, no item -> mine anyway
    CHECK(ai::LockKeyItemBlocks(true, false, false));  // a locked chest whose only way in is the key
    CHECK(!ai::LockKeyItemBlocks(true, true, false));  // key in the bags
    CHECK(!ai::LockKeyItemBlocks(false, false, false)); // no key row at all
}

int main()
{
    TestKeyItemIsAnAlternativeToTheSkill();
    TestNearbyNodeIsQueued();
    TestNoNodeOrNoSkillIsNotGathering();
    TestMissingProfessionOrToolLeavesTheNodeAlone();
    TestOutOfSightAndOutOfReachAreRefused();
    TestHostileAndBagsRefuseLast();

    std::printf("PASS: test_gather_loot_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
