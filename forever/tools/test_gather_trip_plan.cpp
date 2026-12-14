// Behaviour test of the gathering node trip rule (issue #302, forever/src/host/travel/TbGatherTripPlan.h): which free bot
// walks to a herb or ore node, and which nodes the need's probe may count. Pure: no core header.
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_gather_trip_plan.cpp -o /tmp/test_gather_trip_plan && /tmp/test_gather_trip_plan
#include "forever/src/host/travel/TbGatherTripPlan.h"
#include "ai/playerbot/policy/rpg/ZoneMigratePolicy.h"
#include "ai/playerbot/DeathClusterPolicy.h"
#include "ai/playerbot/GatherSpotPolicy.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <initializer_list>
#include <utility>
#include <vector>

namespace T = tbhost::travel;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

namespace
{
T::GatherTripFacts Ready(uint32_t purpose = T::kGatherMiningPurpose)
{
    T::GatherTripFacts f;
    f.purpose = purpose;
    f.professionsOn = true;
    f.freeBot = true;
    f.level = 20;
    f.hasSkill = true;
    f.skill = 60;
    f.skillCap = 100;
    f.nodeInReach = true;
    return f;
}

void TestAFreeGathererWithHeadroomAndANodeGoes()
{
    CHECK(T::GatherTripNeeded(Ready(T::kGatherMiningPurpose)));
    CHECK(T::GatherTripNeeded(Ready(T::kGatherHerbalismPurpose)));
}

void TestOffByDefault()
{
    // TortoiseBots.World.Professions = 0 (the default): the host never gathers, so no bot ever walks to a node.
    T::GatherTripFacts f = Ready();
    f.professionsOn = false;
    CHECK(!T::GatherTripWorthProbing(f));
    CHECK(!T::GatherTripNeeded(f));
}

void TestOnlyFreeBotsWithoutARealMaster()
{
    T::GatherTripFacts f = Ready();
    f.freeBot = false;
    CHECK(!T::GatherTripNeeded(f));
    f = Ready();
    f.realPlayerMaster = true;
    CHECK(!T::GatherTripNeeded(f));
}

void TestLevelTenAndUp()
{
    T::GatherTripFacts f = Ready();
    f.level = 9;
    CHECK(!T::GatherTripNeeded(f));
    f.level = 10;
    CHECK(T::GatherTripNeeded(f));
    CHECK(T::kGatherTripMinLevel == 10);
}

void TestSkillKnownAndBelowItsCap()
{
    T::GatherTripFacts f = Ready();
    f.hasSkill = false;
    CHECK(!T::GatherTripNeeded(f));
    f = Ready();
    f.skill = f.skillCap;      // no skill-up left in this rank
    CHECK(!T::GatherTripNeeded(f));
    f.skill = f.skillCap - 1;
    CHECK(T::GatherTripNeeded(f));
}

void TestNoNodeInReachStaysHome()
{
    T::GatherTripFacts f = Ready();
    f.nodeInReach = false;
    CHECK(T::GatherTripWorthProbing(f));   // the probe is asked...
    CHECK(!T::GatherTripNeeded(f));        // ...and its "none" keeps the bot home
}

void TestTheProbeRunsOnlyAfterTheCheapChecks()
{
    // Every refusal that does not need the search is decided by WorthProbing, whatever the probe would answer.
    T::GatherTripFacts f = Ready();
    f.level = 5;
    f.nodeInReach = true;
    CHECK(!T::GatherTripWorthProbing(f));
    f = Ready();
    f.professionsOn = false;
    CHECK(!T::GatherTripWorthProbing(f));
}

void TestOnlyTheTwoNodePurposes()
{
    // Skinning (1 << 14) and fishing (1 << 17) are never a node trip here; nor is any other purpose.
    for (uint32_t purpose : { 1u << 14, 1u << 17, 1u << 7, 0u, 1u << 15 | 1u << 16 })
    {
        T::GatherTripFacts f = Ready(purpose);
        CHECK(!T::GatherTripNeeded(f));
        CHECK(T::GatherSkillForPurpose(purpose) == 0);
    }
    CHECK(T::GatherSkillForPurpose(T::kGatherMiningPurpose) == T::kSkillMining);
    CHECK(T::GatherSkillForPurpose(T::kGatherHerbalismPurpose) == T::kSkillHerbalism);
}

void TestNodePurposeFromTheLockSkill()
{
    CHECK(T::GatherPurposeForLockSkill(186) == T::kGatherMiningPurpose);
    CHECK(T::GatherPurposeForLockSkill(182) == T::kGatherHerbalismPurpose);
    CHECK(T::GatherPurposeForLockSkill(0) == 0);
    CHECK(T::GatherPurposeForLockSkill(393) == 0);   // skinning
    CHECK(T::GatherPurposeForLockSkill(633) == 0);   // lockpicking
    CHECK(T::GatherPurposeForLockSkill(356) == 0);   // fishing
}

void TestTheProbeCountsOnlyWhatThePickTakes()
{
    // Issue #460: the probe may not approve a node the pick then refuses for the bot's own memory.
    CHECK(T::GatherProbePointAccepted(true, false, false));
    CHECK(!T::GatherProbePointAccepted(false, false, false));
    CHECK(!T::GatherProbePointAccepted(true, true, false));
    CHECK(!T::GatherProbePointAccepted(true, false, true));
}

void TestLocalWindow()
{
    CHECK(T::kGatherRequestWindowYd == 2500.0f);
}

void TestTheProbeNeverWaits()
{
    using T::ProbeStep;
    CHECK(T::NextProbeStep(false, 0, false, false, 0) == ProbeStep::Launch);
    CHECK(T::NextProbeStep(false, 0, true, false, 0) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(true, 999999, true, false, 5) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(false, 0, true, true, 0) == ProbeStep::Collect);
    CHECK(T::NextProbeStep(true, 29999, false, false, 0) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(true, 30000, false, false, 0) == ProbeStep::Launch);
    CHECK(T::NextProbeStep(true, -5, false, false, 0) == ProbeStep::Launch);
}

void TestTheProbeBudget()
{
    using T::ProbeStep;
    CHECK(T::kGatherProbeBudget == 2);
    CHECK(T::NextProbeStep(false, 0, false, false, 1) == ProbeStep::Launch);
    CHECK(T::NextProbeStep(false, 0, false, false, 2) == ProbeStep::Defer);
    CHECK(T::NextProbeStep(true, 60000, false, false, 7) == ProbeStep::Defer);
    CHECK(T::NextProbeStep(true, 1, false, false, 99) == ProbeStep::UseAnswer);
}

void TestASecondSpawnOfTheSameNodeCounts()
{
    T::ProbePoint nearEmpty;
    nearEmpty.active = true;
    nearEmpty.emptySpotRemembered = true;
    T::ProbePoint second;
    second.active = true;
    T::ProbePoint const onlyFirst[] = { nearEmpty };
    T::ProbePoint const both[] = { nearEmpty, second };
    CHECK(!T::AnyProbePointAccepted(onlyFirst));
    CHECK(T::AnyProbePointAccepted(both));
    T::ProbePoint parked;
    parked.active = true;
    parked.errandParked = true;
    T::ProbePoint const parkedThenGood[] = { parked, second };
    CHECK(T::AnyProbePointAccepted(parkedThenGood));
}

T::SpawnCandidate Spawn(float distance, bool valid = true, bool sameMap = true)
{
    T::SpawnCandidate c;
    c.distance = distance;
    c.levelValid = valid;
    c.sameMap = sameMap;
    return c;
}

void TestAnInvalidNearestSpawnDoesNotHideAValidFartherOne()
{
    // Review of 4eba29dd5, medium 2: the nearest spawn (60 yd, the 100 yd partition) fails the area gate; a farther one
    // of the same node at 1400 yd (the 2000 yd partition) passes and is inside the 2500 yd window. It must be offered.
    std::vector<T::SpawnCandidate> const c = { Spawn(60.0f, false), Spawn(1400.0f), Spawn(3000.0f) };
    std::vector<std::size_t> const picked = T::PickSpawns(c, 2500.0f);
    CHECK(picked.size() == 1);
    CHECK(!picked.empty() && picked[0] == 1);
    // Filed under its own partition, not the nearest spawn's.
    std::vector<uint32_t> const parts = { 100, 250, 500, 1000, 2000, 3000 };
    CHECK(T::PartitionKeyFor(1400.0f, parts) == 2000u * 2000u);
    CHECK(T::PartitionKeyFor(60.0f, parts) == 100u * 100u);
    CHECK(T::PartitionKeyFor(99.9f, parts) == 100u * 100u);
    CHECK(T::PartitionKeyFor(100.0f, parts) == 250u * 250u);
    CHECK(T::PartitionKeyFor(5000.0f, parts) == 0u);
}

void TestSpawnPickIsNearestFirstAndBounded()
{
    CHECK(T::kGatherSpawnsPerEntry == 4);
    std::vector<T::SpawnCandidate> const c = { Spawn(900), Spawn(100), Spawn(50, true, false), Spawn(300), Spawn(700),
        Spawn(200), Spawn(2600), Spawn(400, false) };
    std::vector<std::size_t> const picked = T::PickSpawns(c, 2500.0f);
    CHECK(picked.size() == 4);
    if (picked.size() == 4)
    {
        CHECK(picked[0] == 1);   // 100
        CHECK(picked[1] == 5);   // 200
        CHECK(picked[2] == 3);   // 300
        CHECK(picked[3] == 4);   // 700 (the other map, the invalid one and the one past the window are out)
    }
    CHECK(T::PickSpawns({}, 2500.0f).empty());
}

void TestAResultBelongsToWhereItWasAsked()
{
    // Review of 4eba29dd5, medium 1.
    CHECK(T::ResultUsable(true, true, true, 0.0f, 0));
    CHECK(T::ResultUsable(true, true, true, 50.0f, 60000));
    CHECK(!T::ResultUsable(false, true, true, 0.0f, 0));        // another map
    CHECK(!T::ResultUsable(true, false, true, 0.0f, 0));        // another instance
    CHECK(!T::ResultUsable(true, true, false, 0.0f, 0));        // a relog: another session
    CHECK(!T::ResultUsable(true, true, true, 50.5f, 0));        // walked off
    CHECK(!T::ResultUsable(true, true, true, 0.0f, 60001));     // too old
    CHECK(!T::ResultUsable(true, true, true, 0.0f, -1));        // clock went back
}

void TestADroppedOrReaskedResultStartsTheBackoff()
{
    using T::ProbeStep;
    CHECK(T::CollectedResultKept(true, false));
    CHECK(!T::CollectedResultKept(false, false));   // bot left the origin while the search ran
    CHECK(!T::CollectedResultKept(true, true));     // held, but no point and area keys were read: re-ask
    CHECK(!T::CollectedResultKept(false, true));
    CHECK(T::NextProbeStep(false, 0, false, false, 0, T::kGatherProbeBudget, true, true) == ProbeStep::UseAnswer);
}

void TestASearchBackoffStopsTheTightLoop()
{
    // A result dropped for walking off the origin (or a stale answer there) waits kGatherSearchBackoffMs before the
    // next launch; a fresh answer still short-circuits a backoff, and a pending search is collected as before.
    using T::ProbeStep;
    CHECK(T::kGatherSearchBackoffMs > T::kGatherProbeTtlMs);
    CHECK(T::NextProbeStep(false, 0, false, false, 0, T::kGatherProbeBudget, true, true) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(true, T::kGatherProbeTtlMs, false, false, 0, T::kGatherProbeBudget, true, true) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(true, T::kGatherProbeTtlMs, false, false, 0, T::kGatherProbeBudget, true, false) == ProbeStep::Launch);
    CHECK(T::NextProbeStep(true, 1000, false, false, 0, T::kGatherProbeBudget, true, true) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(false, 0, true, true, 0, T::kGatherProbeBudget, true, true) == ProbeStep::Collect);
    CHECK(T::NextProbeStep(false, 0, true, false, 0, T::kGatherProbeBudget, true, true) == ProbeStep::UseAnswer);
}

void TestTheReaper()
{
    CHECK(!T::SlotReapable(true, false, 999999));   // a running search is never dropped
    CHECK(T::SlotReapable(true, true, 120000));
    CHECK(!T::SlotReapable(false, false, 119999));
    CHECK(T::SlotReapable(false, false, 120000));
    CHECK(T::SlotReapable(false, false, -1));
}

void TestCollectionIsCheapAndBounded()
{
    // Review of 439867098, high 1.
    using T::ProbeStep;
    // A finished search waits when the shared window is full.
    CHECK(T::NextProbeStep(false, 0, true, true, 0, T::kGatherProbeBudget, false) == ProbeStep::UseAnswer);
    CHECK(T::NextProbeStep(false, 0, true, true, 0, T::kGatherProbeBudget, true) == ProbeStep::Collect);
    // The window: four collections per 100 ms over all bots.
    T::CollectWindow w;
    CHECK(T::TakeCollectSlot(w, 1000));
    CHECK(T::TakeCollectSlot(w, 1010));
    CHECK(T::TakeCollectSlot(w, 1020));
    CHECK(T::TakeCollectSlot(w, 1030));
    CHECK(!T::TakeCollectSlot(w, 1050));
    CHECK(!T::TakeCollectSlot(w, 1099));
    CHECK(T::TakeCollectSlot(w, 1100));    // a new window
    CHECK(T::TakeCollectSlot(w, 500));     // the clock went back: a new window, never stuck
    // Stop at the first pass; with none, every kept point is looked at (review of a024157fd: no fixed prefix).
    std::size_t asked = 0, looked = 0;
    CHECK(T::FirstLivePass(10, [&](std::size_t i) { ++asked; return i == 2; }, &looked));
    CHECK(asked == 3 && looked == 3);
    asked = 0;
    CHECK(!T::FirstLivePass(100, [&](std::size_t) { ++asked; return false; }, &looked));
    CHECK(asked == 100 && looked == 100);
    // The live check.
    CHECK(T::LiveSpawnPasses(false, false, false, false));   // far: the worker's static verdict stands
    CHECK(T::LiveSpawnPasses(false, false, true, true));     // near and seen
    CHECK(!T::LiveSpawnPasses(false, false, true, false));   // near, not there (picked)
    CHECK(!T::LiveSpawnPasses(true, false, false, false));   // the errand the bot died on
    CHECK(!T::LiveSpawnPasses(false, true, false, false));   // remembered empty
}

void TestAChosenTripIsNotCancelledByWalking()
{
    // Review of 439867098, high 2: on the trip, the probe (origin-scoped, false once the bot walked off) does not matter.
    CHECK(T::GatherNeedAnswer(true, true, false));
    CHECK(T::GatherNeedAnswer(true, false, true));
    CHECK(!T::GatherNeedAnswer(true, false, false));
    // Eligibility still ends it (skill capped, key off, owned...).
    CHECK(!T::GatherNeedAnswer(false, true, true));
}

void TestTheTripFollowsTheIndexAndTheLiveKey()
{
    // #511: the node index is built once at start; a reload alone cannot turn the trip on (no index to probe), and a
    // reload to off stops it (the host no longer gathers on arrival).
    CHECK(T::GatherTravelOn(true, true));
    CHECK(!T::GatherTravelOn(false, true));   // turned on by reload after start: restart needed
    CHECK(!T::GatherTravelOn(true, false));   // turned off by reload
    CHECK(!T::GatherTravelOn(false, false));
}

void TestAreaKeysStayOffTheWorker()
{
    // Review of 64145bd1f (high): area reads on the bot's thread share one window over all bots.
    T::CollectWindow w;
    for (uint32_t i = 0; i < T::kGatherAreaFillsPerWindow; ++i)
        CHECK(T::TakeWindowSlot(w, 1000, T::kGatherAreaFillsPerWindow));
    CHECK(!T::TakeWindowSlot(w, 1050, T::kGatherAreaFillsPerWindow));   // full until the window turns
    CHECK(T::TakeWindowSlot(w, 1100, T::kGatherAreaFillsPerWindow));    // a new window
    CHECK(T::TakeWindowSlot(w, 900, T::kGatherAreaFillsPerWindow));     // a clock step back opens one too
    // The collection window is the same rule with its own limit.
    T::CollectWindow c;
    for (uint32_t i = 0; i < T::kGatherCollectsPerWindow; ++i)
        CHECK(T::TakeCollectSlot(c, 5000));
    CHECK(!T::TakeCollectSlot(c, 5001));
    // Search again soon only when nothing passed and this collection read keys the search lacked.
    CHECK(T::ReaskAfterAreaFill(false, 3));
    CHECK(!T::ReaskAfterAreaFill(false, 0));
    CHECK(!T::ReaskAfterAreaFill(true, 3));
}

void TestTheWorkerPreparesABoundedNearestFirstWalk()
{
    // Review of 64145bd1f (medium 3): the worker prepares the walk, nearest first; since a024157fd it is every kept spawn.
    std::vector<float> d;
    for (int i = 0; i < 40; ++i)
        d.push_back(float((i * 37) % 41) * 10.0f);
    auto const walk = T::NearestFirst(d, d.size(), [](float x) { return x; });
    CHECK(walk.size() == d.size());
    bool sorted = true;
    for (std::size_t i = 1; i < walk.size(); ++i)
        sorted = sorted && walk[i - 1] <= walk[i];
    CHECK(sorted);
    CHECK(walk.front() == 0.0f);
    // Fewer than the limit: all of them, ties keep their order.
    std::vector<std::pair<float, int>> ties = { { 5.0f, 1 }, { 1.0f, 2 }, { 5.0f, 3 } };
    auto const t = T::NearestFirst(ties, 16, [](std::pair<float, int> const& p) { return p.first; });
    CHECK(t.size() == 3 && t[0].second == 2 && t[1].second == 1 && t[2].second == 3);
}

T::SpawnCandidate Seen(float distance, bool inSight, bool rememberedEmpty = false)
{
    T::SpawnCandidate c = Spawn(distance);
    c.inSight = inSight;
    c.rememberedEmpty = rememberedEmpty;
    return c;
}

void TestRememberedOrUnseenNearSpawnsDoNotHideAFifth()
{
    // Adversarial review of 718013e82, medium 2: the four nearest spawns are remembered empty and a fifth, 1800 yd off,
    // stands. The memory is applied before the pick, so the fifth is kept.
    std::vector<T::SpawnCandidate> const remembered = { Seen(40, true, true), Seen(60, true, true), Seen(300, false, true),
        Seen(500, false, true), Seen(1800, false) };
    std::vector<std::size_t> const a = T::PickSpawns(remembered, 2500.0f);
    CHECK(a.size() == 1 && a[0] == 4);
    // Spawns within sight that the collection will find gone (not remembered yet): the nearest beyond sight are kept
    // beside them, nearest first overall. Within sight every one is kept (reviews of 8028ba2f7 and 00ff2674b: only the
    // collection sees which stand); beyond sight at most kGatherSpawnsPerEntry.
    std::vector<T::SpawnCandidate> const near = { Seen(20, true), Seen(30, true), Seen(40, true), Seen(50, true),
        Seen(60, true), Seen(900, false), Seen(1200, false), Seen(1300, false), Seen(1400, false), Seen(2000, false) };
    std::vector<std::size_t> const b = T::PickSpawns(near, 2500.0f);
    CHECK(b.size() == 5 + T::kGatherSpawnsPerEntry);
    if (b.size() == 9)
        CHECK(b[0] == 0 && b[4] == 4 && b[5] == 5 && b[8] == 8);   // all 5 in sight; 2000 (beyond, fifth) out
    // Within sight counts from the search centre with the drift the result allows to spare.
    CHECK(T::InSightOfOrigin(100.0f + T::kGatherOriginDriftYd, 100.0f));
    CHECK(!T::InSightOfOrigin(100.0f + T::kGatherOriginDriftYd + 0.1f, 100.0f));
}

void TestTheWalkKeepsRoomForSpawnsBeyondSight()
{
    // Reviews of a024157fd (medium 2) and 00ff2674b: ONE node with 17 spawns in sight, the nearest 16 depleted and the 17th
    // standing. No cap within sight and no fixed prefix in the live check: every probe cycle keeps all 17, the walk holds
    // them nearest first, and the live check reaches the 17th.
    std::vector<T::SpawnCandidate> node;
    for (int i = 0; i < 17; ++i)
    {
        T::SpawnCandidate x; x.sameMap = true; x.levelValid = true; x.distance = 5.0f + i; x.inSight = true;
        node.push_back(x);
    }
    for (int cycle = 0; cycle < 3; ++cycle)   // the answer expires and the search runs again: the same, never stuck
    {
        auto const kept = T::PickSpawns(node, 2500.0f);
        CHECK(kept.size() == 17);
        std::vector<std::size_t> walk = T::NearestFirst(kept, kept.size(), [&](std::size_t i) { return node[i].distance; });
        std::size_t looked = 0;
        bool const found = T::FirstLivePass(walk.size(), [&](std::size_t k) { return T::LiveSpawnPasses(false, false, true, walk[k] == 16); }, &looked);
        CHECK(found && looked == 17);
    }
    // The old caps (16 within sight per node, a 16-point walk) answered no every cycle.
    std::vector<std::size_t> old;
    for (std::size_t i = 0; i < 16; ++i)
        old.push_back(i);
    CHECK(!T::FirstLivePass(old.size(), [&](std::size_t k) { return T::LiveSpawnPasses(false, false, true, old[k] == 16); }));
    // Beyond sight the cap stays.
    for (auto& x : node)
        x.inSight = false;
    CHECK(T::PickSpawns(node, 2500.0f).size() == T::kGatherSpawnsPerEntry);
}

void TestTheStarterNodeFloorFollowsTheSkill()
{
    // Adversarial review of 718013e82, medium 3: the node rule and the location rule share one skill test, so a level 12
    // bot with mining 1 keeps its Copper Vein (the floor is off below the next tier, req 65) in both.
    CHECK(!ai::GatherOutgrownFloorApplies(1));
    CHECK(!ai::GatherOutgrownFloorApplies(64));
    CHECK(ai::GatherOutgrownFloorApplies(65));
    CHECK(ai::GatherOutgrownFloorApplies(150));
}
} // namespace

void TestEveryRefusalHasItsReason()
{
    // The need's log line names why it refused (live check of 5fed5a8ea: nothing said whether it ran or refused).
    T::GatherTripFacts f = Ready();
    CHECK(T::GatherNeedRefusal(f) == nullptr);
    auto reason = [](T::GatherTripFacts g) { char const* r = T::GatherNeedRefusal(g); return std::string(r ? r : ""); };
    f = Ready(); f.purpose = 1u << 17;           CHECK(reason(f) == "not-a-gather-purpose");
    f = Ready(); f.professionsOn = false;        CHECK(reason(f) == "professions-off");
    f = Ready(); f.freeBot = false;              CHECK(reason(f) == "not-a-free-bot");
    f = Ready(); f.realPlayerMaster = true;      CHECK(reason(f) == "real-player-master");
    f = Ready(); f.level = 9;                    CHECK(reason(f) == "below-level-10");
    f = Ready(); f.hasSkill = false;             CHECK(reason(f) == "no-skill");
    f = Ready(); f.skill = f.skillCap;           CHECK(reason(f) == "skill-at-cap");
    // The probe gate and the reason never disagree.
    for (T::GatherTripFacts g : { Ready(), [] { auto h = Ready(); h.level = 9; return h; }() })
        CHECK(T::GatherTripWorthProbing(g) == (T::GatherNeedRefusal(g) == nullptr));
}

void TestTheCapIsTheRanksNotTheLevels()
{
    // forever-test5, 5fed5a8ea: Fenwinkum, level 11, Herbalism 55/75 (Apprentice). The need read min(75, level x 5) = 55
    // and refused every herb trip while its own nearby gathering took it to 57. The cap is the rank's: 75.
    T::GatherTripFacts f = Ready(T::kGatherHerbalismPurpose);
    f.level = 11;
    f.skill = 55;
    f.skillCap = 75;
    CHECK(T::GatherNeedRefusal(f) == nullptr);
    CHECK(T::GatherTripNeeded(f));
}

void TestParkedNodesDoNotFillTheWalk()
{
    // Review of 8907ec633: four parked herb nodes with four spawns each beyond sight fill the 16-point walk, and a fifth,
    // unparked node farther away never reached the collection, which then answered no. The worker now skips nodes the
    // bot had parked when it asked (the snapshot in GatherSearchMemory), before the walk is cut.
    struct P { int32_t entry; float distance; };
    uint32_t const herb = T::kGatherHerbalismPurpose;
    uint32_t const now = 100000;
    ai::ErrandPark parks[ai::kErrandParkSlots] = {};
    for (uint32_t i = 0; i < ai::kErrandParkSlots; ++i)
        parks[i] = { herb, -int32_t(1000 + i), now + 60000 };   // four nodes parked for another minute
    std::vector<P> kept;
    for (int32_t node = 0; node < 4; ++node)
        for (int spawn = 0; spawn < 4; ++spawn)
            kept.push_back({ -(1000 + node), 100.0f + node * 4 + spawn });   // 16 parked spawns, all beyond sight
    kept.push_back({ -2000, 900.0f });                                         // the usable node, farther away
    auto parked = [&](P const& p) { return ai::IsErrandParked(herb, p.entry, now, parks, ai::kErrandParkSlots); };
    auto byDistance = [](P const& p) { return p.distance; };
    auto collect = [&](std::vector<P> const& walk)
    {
        return T::FirstLivePass(walk.size(), [&](std::size_t i) { return T::LiveSpawnPasses(parked(walk[i]), false, false, false); });
    };
    // Before: the walk is cut first, so the usable node never reaches the collection.
    CHECK(!collect(T::NearestFirst(kept, 16, byDistance)));   // the walk was cut to 16 points then
    // Now: parked nodes are skipped before the cut.
    std::vector<P> unparked;
    for (P const& p : kept)
        if (!parked(p))
            unparked.push_back(p);
    auto const walk = T::NearestFirst(unparked, unparked.size(), byDistance);
    CHECK(walk.size() == 1 && walk[0].entry == -2000);
    CHECK(collect(walk));
    // A park that ran out no longer hides its node.
    CHECK(!ai::IsErrandParked(herb, -1000, now + 60001, parks, ai::kErrandParkSlots));
}

void TestAreasAreReadOnLoadedGridsOnly()
{
    // Review of 789d83666: no terrain file is loaded by an area read, and a cold tile's first answer is never kept.
    CHECK(T::AreaReadAllowed(true, true));
    CHECK(!T::AreaReadAllowed(true, false));    // not loaded: stays missing, read later
    CHECK(!T::AreaReadAllowed(false, true));    // another map than the bot's
    CHECK(!T::AreaReadAllowed(false, false));
    // A collection that could read nothing does not ask again at once (no busy loop on unloaded grids).
    CHECK(!T::ReaskAfterAreaFill(false, 0));
}

void TestALoadedSpawnIsNotCrowdedOutByUnloadedOnes()
{
    // Review of 80aa4eb3b: the 32 nearest spawns missing an area key sat in unloaded grids, where no area is read, and
    // the loaded 33rd never got its turn. The worker now hands back only spawns on grids the bot's map had loaded.
    struct M { float distance; uint32_t grid; };
    std::vector<M> missing;
    for (int i = 0; i < 32; ++i)
        missing.push_back({ 100.0f + i, 7u });       // grid 7: not loaded
    missing.push_back({ 900.0f, 9u });               // grid 9: loaded, farther
    std::vector<uint32_t> const loaded = { 3u, 9u, 12u };   // sorted ids
    auto gridOf = [](M const& m) { return m.grid; };
    auto byDistance = [](M const& m) { return m.distance; };
    // Before: the nearest 32 only, all unreadable.
    auto const before = T::NearestFirst(missing, T::kGatherAreaMissMax, byDistance);
    CHECK(before.size() == 32);
    bool anyLoaded = false;
    for (M const& m : before)
        anyLoaded = anyLoaded || m.grid == 9u;
    CHECK(!anyLoaded);
    // Now: the loaded one is handed back.
    auto const now = T::MissingOnLoadedGrids(missing, loaded, T::kGatherAreaMissMax, gridOf, byDistance);
    CHECK(now.size() == 1 && now[0].grid == 9u && now[0].distance == 900.0f);
    // Nearest first and bounded among the loaded ones too.
    std::vector<M> many;
    for (int i = 40; i > 0; --i)
        many.push_back({ float(i), 3u });
    auto const bounded = T::MissingOnLoadedGrids(many, loaded, T::kGatherAreaMissMax, gridOf, byDistance);
    CHECK(bounded.size() == T::kGatherAreaMissMax && bounded.front().distance == 1.0f);
    // Nothing loaded: nothing handed back (and so no area read, no re-ask: ReaskAfterAreaFill(false, 0)).
    CHECK(T::MissingOnLoadedGrids(missing, {}, T::kGatherAreaMissMax, gridOf, byDistance).empty());
}

void TestTheTripArrivesAtItsSelectedSpawn()
{
    // Review of 7ea52871e: arrival measured to the node's nearest spawn. The bot stood at depleted spawn A, picked spawn B
    // 500 yd away, "arrived" at once and worked at A, never walking. Now READY -> TRAVEL -> WORK only at B.
    enum class St { Ready, Travel, Work };
    float const radius = 5.0f;                       // the destination's arrival radius (INTERACTION_DISTANCE)
    auto step = [&](St s, bool sameMap, float toSelected)
    {
        if (s == St::Ready)
            return St::Travel;
        if (s == St::Travel && T::GatherArrived(sameMap, toSelected, radius))
            return St::Work;
        return s;
    };
    float const toNearestSpawnA = 0.0f;   // what the old IsIn(bot) measured: the bot is on spawn A
    float toB = 500.0f;                   // the selected spawn
    St s = step(St::Ready, true, toB);
    CHECK(s == St::Travel);
    CHECK(toNearestSpawnA <= radius);     // the old check would have arrived here
    s = step(s, true, toB);
    CHECK(s == St::Travel);               // not at B: keeps travelling
    toB = 3.0f;                           // walked to B
    s = step(s, true, toB);
    CHECK(s == St::Work);
    // Another map is never arrived, whatever the coordinates say.
    CHECK(!T::GatherArrived(false, 0.0f, radius));
    CHECK(T::GatherArrived(true, radius, radius));
}

void TestAMinerWithoutAPickIsRefused()
{
    // Review of 7ea52871e: with AutoTools off a miner without a pick kept walking to ore it could not mine.
    T::GatherTripFacts f = Ready(T::kGatherMiningPurpose);
    f.hasTool = false;
    CHECK(std::string(T::GatherNeedRefusal(f)) == "no-tool");
    CHECK(!T::GatherTripNeeded(f));
    f.hasTool = true;
    CHECK(T::GatherTripNeeded(f));
    // Herbalism needs no tool: the fact stays true for it (HasRequiredGatherTool returns true for any other skill).
    CHECK(Ready(T::kGatherHerbalismPurpose).hasTool);
}

void TestASpawnInAnUnloadedGridIsReadAtBoot()
{
    // Review of b7b5392f0 (medium 1): a good node 1500 yd away in a grid no bot or player had loaded never got its area,
    // so no search judged it. The boot fill reads every gather spawn's area once (grid by grid, at boot), so such a
    // spawn has its key before any bot asks and is judged like any other; it is never one of the missing.
    struct M { float distance; uint32_t grid; bool kept; };
    std::vector<uint32_t> const loadedAroundBot = { 5u };          // the bot's own grid only
    M farGood{ 1500.0f, 11u, false };                              // grid 11: nobody there
    auto gridOf = [](M const& m) { return m.grid; };
    auto byDistance = [](M const& m) { return m.distance; };
    // Without a key it can only be "missing", and an unloaded grid is never read during play.
    CHECK(T::MissingOnLoadedGrids(std::vector<M>{ farGood }, loadedAroundBot, T::kGatherAreaMissMax, gridOf, byDistance).empty());
    CHECK(!T::AreaReadAllowed(true, false));
    // The boot fill gives it its key, so the worker judges it directly (KeptAreaKey) and it is no longer missing.
    farGood.kept = true;
    std::vector<M> missing;
    for (M const& m : { farGood })
        if (!m.kept)
            missing.push_back(m);
    CHECK(missing.empty());
    // The fill frees its released grids in bounded steps.
    CHECK(T::kBootFillCleanupEvery > 0 && T::kBootFillCleanupEvery <= 64);
}

void TestAnEmptySelectedSpawnIsRemembered()
{
    // Review of b7b5392f0 (medium 2): "could still gather here" was the template's IsPossible, judged at the node's nearest
    // spawn. With that nearest spawn ineligible (e.g. a zone the bot outgrew) and the selected one eligible but empty,
    // the empty spawn was never remembered and was picked again. It is now judged at the selected spawn.
    bool const inSight = true;
    bool const nodeStanding = false;            // the selected spawn is empty
    bool const possibleAtNearest = false;       // the old answer
    bool const possibleAtSelected = true;       // the answer at the spawn itself
    CHECK(!ai::ShouldMarkGatherSpotEmpty(inSight, possibleAtNearest, nodeStanding));   // before: never remembered
    CHECK(ai::ShouldMarkGatherSpotEmpty(inSight, possibleAtSelected, nodeStanding));   // now: remembered
    // A spawn the bot could not gather at anyway, or one still standing, is never remembered as empty.
    CHECK(!ai::ShouldMarkGatherSpotEmpty(inSight, false, false));
    CHECK(!ai::ShouldMarkGatherSpotEmpty(inSight, true, true));
}

void TestRefusedSpawnsDoNotFillTheKeptPlaces()
{
    // Review of 2de4d5ef8 (medium 2): PickSpawns kept 4 spawns per node before the pick's death-spot and enemy-home-zone
    // refusals, so 4 refused spawns filled the places and hid a safe fifth. Those refusals now count before the cut.
    auto spawnAt = [](float d) { T::SpawnCandidate c; c.sameMap = true; c.levelValid = true; c.distance = d; c.inSight = false; return c; };
    std::vector<T::SpawnCandidate> c;
    for (int i = 0; i < 4; ++i)
    {
        c.push_back(spawnAt(100.0f + i));
        c.back().deathSpotAvoided = true;          // four spawns in the bot's death spots, nearest
    }
    c.push_back(spawnAt(700.0f));                  // a safe fifth
    auto kept = T::PickSpawns(c, 2500.0f);
    CHECK(kept.size() == 1 && kept[0] == 4);
    // The same for spawns in the enemy faction's home zone.
    for (auto& x : c)
    {
        x.deathSpotAvoided = false;
        x.enemyHomeZone = true;
    }
    c.back().enemyHomeZone = false;
    kept = T::PickSpawns(c, 2500.0f);
    CHECK(kept.size() == 1 && kept[0] == 4);
    // Nothing refused: the four nearest are kept, as before.
    for (auto& x : c)
        x.enemyHomeZone = false;
    CHECK(T::PickSpawns(c, 2500.0f).size() == 4);
}

void TestSpawnsRefusedOnTheRouteGiveWayToAFifth()
{
    // Reviews of a592825b0 and 42152385: the search keeps 4 spawns per node before the pick's route and navmesh gates. A
    // fixed 8-slot book evicted refusals, so 12 refused spawns kept coming back and a reachable 13th never reached the
    // pick. Every refusal is now kept (the probe slot's set) while RefusalsStillHold, and each search skips them all.
    auto spawnAt = [](float d) { T::SpawnCandidate c; c.sameMap = true; c.levelValid = true; c.distance = d; return c; };
    std::vector<T::SpawnCandidate> c;
    for (int i = 0; i < 12; ++i)
        c.push_back(spawnAt(100.0f + i));          // twelve the route/mesh gates refuse
    c.push_back(spawnAt(900.0f));                  // a reachable 13th
    std::vector<std::size_t> refused;              // the slot's set (spawn identities)
    std::size_t rounds = 0;
    bool reached = false;
    while (rounds < 10 && !reached)
    {
        ++rounds;
        for (std::size_t i = 0; i < c.size(); ++i)
            c[i].unreachable = std::find(refused.begin(), refused.end(), i) != refused.end();
        for (std::size_t i : T::PickSpawns(c, 2500.0f))
        {
            if (i == 12)
                reached = true;                    // the pick takes it: the route passes
            else
                refused.push_back(i);              // the pick refuses it: kept, never evicted
        }
    }
    CHECK(reached);
    CHECK(rounds == 4);                            // 3 rounds of 4 refused, then the 13th
    CHECK(refused.size() == 12);
    // Refusals belong to where the bot is: same map, instance and session, within the drift, for about a respawn.
    CHECK(T::RefusalsStillHold(true, true, true, 10.0f, 1000));
    CHECK(!T::RefusalsStillHold(true, true, true, T::kGatherRefusalDriftYd + 1.0f, 1000));
    CHECK(!T::RefusalsStillHold(true, true, false, 0.0f, 1000));
    CHECK(!T::RefusalsStillHold(false, true, true, 0.0f, 1000));
    CHECK(!T::RefusalsStillHold(true, true, true, 0.0f, T::kGatherRefusalKeepMs + 1));
}

void TestANodeStandsOnlyAtItsOwnSpawn()
{
    // Review of a592825b0 (medium 2): the entry alone let standing spawn B in sight validate empty spawn A.
    float const r = 10.0f;
    CHECK(T::NodeStandsAtSpawn(true, 3.0f * 3.0f, r));          // the node object is at this spawn
    CHECK(!T::NodeStandsAtSpawn(true, 60.0f * 60.0f, r));       // same entry, but at spawn B 60 yd away
    CHECK(!T::NodeStandsAtSpawn(false, 0.0f, r));               // another entry at this spawn
    CHECK(T::NodeStandsAtSpawn(true, r * r, r));
}

void TestDepletedSpawnsInSightDoNotHideAStandingOne()
{
    // Review of 8028ba2f7 (medium 1): the pick kept only 4 spawns of a node within sight before anyone checked they stood;
    // 4 depleted ones hid a 5th standing one. Within sight a node now keeps every spawn, and the collection's live check
    // walks them nearest first.
    auto spawnAt = [](float d) { T::SpawnCandidate c; c.sameMap = true; c.levelValid = true; c.distance = d; c.inSight = true; return c; };
    std::vector<T::SpawnCandidate> c;
    for (int i = 0; i < 4; ++i)
        c.push_back(spawnAt(10.0f + i));           // four depleted, nearest
    c.push_back(spawnAt(30.0f));                   // a fifth that stands
    auto kept = T::PickSpawns(c, 2500.0f);
    CHECK(kept.size() == 5 && kept.back() == 4);
    std::size_t const takeIn = kept.size();
    CHECK(takeIn == 5);
    std::size_t looked = 0;
    bool const found = T::FirstLivePass(takeIn, [&](std::size_t i) { return T::LiveSpawnPasses(false, false, true, kept[i] == 4); }, &looked);
    CHECK(found && looked == 5);
    // Beyond sight the cap stays 4 (those pass the live check unless parked).
    for (auto& x : c)
        x.inSight = false;
    CHECK(T::PickSpawns(c, 2500.0f).size() == T::kGatherSpawnsPerEntry);
}

void TestTheKeptAreaComesFromTheTerrainNotTheCache()
{
    // Review of 8028ba2f7 (medium 2): a TravelMgr spawn caches its first area read; a cold first read stayed wrong. The kept
    // key is asked of the terrain on the loaded tile, never of the spawn.
    struct CachedSpawn
    {
        uint32_t GetMapId() const { return 1; }
        float getX() const { return 10.0f; }
        float getY() const { return 20.0f; }
        float getZ() const { return 30.0f; }
        uint16_t getAreaFlag() const { return 400; }   // the cached (cold, outdoor) answer
    };
    CachedSpawn const spawn;
    uint32_t askedMap = 0;
    float askedX = 0.0f;
    uint16_t const key = T::AreaKeyFromTerrain(spawn, [&](uint32_t map, float x, float, float) { askedMap = map; askedX = x; return 4011u; });
    CHECK(key == 4011);                             // the loaded tile's WMO area
    CHECK(key != spawn.getAreaFlag());
    CHECK(askedMap == 1 && askedX == 10.0f);
}

void TestHostileTownSpawnsDoNotFillTheKeptPlaces()
{
    // Review of a024157fd (medium 1): the 4-beyond-sight cap ran before the pick's hostile-town check, so 4 spawns among
    // hostile guards hid a usable fifth. The check now runs in the worker, before the cap.
    std::vector<T::SpawnCandidate> c;
    for (int i = 0; i < 4; ++i)
    {
        T::SpawnCandidate x; x.sameMap = true; x.levelValid = true; x.distance = 300.0f + i; x.hostileTown = true;
        c.push_back(x);
    }
    T::SpawnCandidate fifth; fifth.sameMap = true; fifth.levelValid = true; fifth.distance = 900.0f;
    c.push_back(fifth);
    auto const kept = T::PickSpawns(c, 2500.0f);
    CHECK(kept.size() == 1 && kept[0] == 4);
}

void TestTheLiveCheckIsCheapFirstAndReadsTheSightListOnce()
{
    // Review of 776de27c3 (medium): each in-sight candidate copied and scanned the whole sight list, before the cheap
    // parked and empty lookups. Now the lookups come first, and the standing nodes are resolved once per collection.
    int parkedAsked = 0, emptyAsked = 0, seenAsked = 0;
    auto ask = [&](bool parked, bool empty, bool inSight, bool seen)
    {
        return T::LiveSpawnPassesInOrder([&] { ++parkedAsked; return parked; }, [&] { ++emptyAsked; return empty; },
            inSight, [&] { ++seenAsked; return seen; });
    };
    // Same answers as LiveSpawnPasses for every input.
    for (int bits = 0; bits < 16; ++bits)
    {
        bool const p = bits & 1, e = bits & 2, w = bits & 4, n = bits & 8;
        CHECK(ask(p, e, w, n) == T::LiveSpawnPasses(p, e, w, n));
    }
    // A parked spawn never reaches the empty lookup or the sight test; an empty one never reaches the sight test.
    parkedAsked = emptyAsked = seenAsked = 0;
    CHECK(!ask(true, false, true, true));
    CHECK(parkedAsked == 1 && emptyAsked == 0 && seenAsked == 0);
    parkedAsked = emptyAsked = seenAsked = 0;
    CHECK(!ask(false, true, true, true));
    CHECK(emptyAsked == 1 && seenAsked == 0);
    // Beyond sight the sight test is never asked.
    seenAsked = 0;
    CHECK(ask(false, false, false, false));
    CHECK(seenAsked == 0);

    // A dense, depleted patch: 40 spawns of one herb in sight, 39 remembered empty and one standing at the 40th. The
    // walk scans the resolved standing list (here one node among many other objects already filtered out) only for
    // the spawns that pass both lookups: once, not 40 times over the sight list.
    std::vector<T::StandingNode> const standing = { { 1617u, 400.0f, 0.0f } };
    std::size_t scans = 0;
    std::size_t looked = 0;
    bool const found = T::FirstLivePass(40, [&](std::size_t i)
    {
        float const x = 10.0f * float(i + 1);
        return T::LiveSpawnPassesInOrder([] { return false; }, [&] { return i < 39; }, true,
            [&] { ++scans; return T::NodeStandsAmong(standing, 1617u, x, 0.0f, 10.0f); });
    }, &looked);
    CHECK(found && looked == 40 && scans == 1);

    // NodeStandsAmong: the node of this entry within the spot radius of this spawn, and nothing else.
    std::vector<T::StandingNode> const mixed = { { 1617u, 0.0f, 60.0f }, { 1731u, 0.0f, 0.0f }, { 1617u, 3.0f, 0.0f } };
    CHECK(T::NodeStandsAmong(mixed, 1617u, 0.0f, 0.0f, 10.0f));      // the 1617 at 3 yd
    CHECK(!T::NodeStandsAmong(mixed, 1617u, 0.0f, 30.0f, 10.0f));    // both 1617s are 27-30 yd off
    CHECK(T::NodeStandsAmong(mixed, 1731u, 0.0f, 0.0f, 10.0f));      // the ore at this spot
    CHECK(!T::NodeStandsAmong(mixed, 2047u, 0.0f, 0.0f, 10.0f));     // no node of that entry
    CHECK(!T::NodeStandsAmong({}, 1617u, 0.0f, 0.0f, 10.0f));
}

int main()
{
    TestAFreeGathererWithHeadroomAndANodeGoes();
    TestOffByDefault();
    TestOnlyFreeBotsWithoutARealMaster();
    TestLevelTenAndUp();
    TestSkillKnownAndBelowItsCap();
    TestNoNodeInReachStaysHome();
    TestTheProbeRunsOnlyAfterTheCheapChecks();
    TestOnlyTheTwoNodePurposes();
    TestNodePurposeFromTheLockSkill();
    TestTheProbeCountsOnlyWhatThePickTakes();
    TestLocalWindow();
    TestTheProbeNeverWaits();
    TestTheProbeBudget();
    TestASecondSpawnOfTheSameNodeCounts();
    TestAnInvalidNearestSpawnDoesNotHideAValidFartherOne();
    TestSpawnPickIsNearestFirstAndBounded();
    TestAResultBelongsToWhereItWasAsked();
    TestADroppedOrReaskedResultStartsTheBackoff();
    TestASearchBackoffStopsTheTightLoop();
    TestTheReaper();
    TestCollectionIsCheapAndBounded();
    TestAChosenTripIsNotCancelledByWalking();
    TestTheTripFollowsTheIndexAndTheLiveKey();
    TestAreaKeysStayOffTheWorker();
    TestTheWorkerPreparesABoundedNearestFirstWalk();
    TestRememberedOrUnseenNearSpawnsDoNotHideAFifth();
    TestTheWalkKeepsRoomForSpawnsBeyondSight();
    TestTheStarterNodeFloorFollowsTheSkill();
    TestEveryRefusalHasItsReason();
    TestTheCapIsTheRanksNotTheLevels();
    TestParkedNodesDoNotFillTheWalk();
    TestAreasAreReadOnLoadedGridsOnly();
    TestALoadedSpawnIsNotCrowdedOutByUnloadedOnes();
    TestTheTripArrivesAtItsSelectedSpawn();
    TestAMinerWithoutAPickIsRefused();
    TestASpawnInAnUnloadedGridIsReadAtBoot();
    TestAnEmptySelectedSpawnIsRemembered();
    TestRefusedSpawnsDoNotFillTheKeptPlaces();
    TestSpawnsRefusedOnTheRouteGiveWayToAFifth();
    TestANodeStandsOnlyAtItsOwnSpawn();
    TestDepletedSpawnsInSightDoNotHideAStandingOne();
    TestTheKeptAreaComesFromTheTerrainNotTheCache();
    TestHostileTownSpawnsDoNotFillTheKeptPlaces();
    TestTheLiveCheckIsCheapFirstAndReadsTheSightListOnce();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
