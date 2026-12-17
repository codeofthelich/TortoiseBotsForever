// Standalone check for ai/playerbot/DungeonPlanPolicy.h:
//   g++ -std=c++17 -Wall -Wextra tools/test_dungeon_plan_policy.cpp -o /tmp/test_dungeon_plan_policy && /tmp/test_dungeon_plan_policy
#include "../ai/playerbot/DungeonPlanPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

static PlanStep Step(std::uint8_t leg, std::uint16_t seq, PlanStepKind kind, float x = 0, float y = 0, float z = 0)
{
    PlanStep step;
    step.leg = leg;
    step.seq = seq;
    step.kind = kind;
    step.x = x;
    step.y = y;
    step.z = z;
    return step;
}

// A gossip's door object and the team flags on the door and object rows: a plan holds one door row per team
// (gossip, open, use_item, use_on, wait_object) and the gossip row names the door it checks.
static void TestDoorRowsAndTeamFlags()
{
    PlanStep talk = Step(0, 1, PlanStepKind::Gossip, 10, 20, 30);
    talk.entry = 3849;
    talk.param = 1;
    talk.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    talk.flags = kPlanFlagHorde;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    talk.flags = kPlanFlagAlliance | kPlanFlagHorde;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    CHECK(StepForTeam(talk, kPlanFlagAlliance) && StepForTeam(talk, kPlanFlagHorde));
    talk.flags = kPlanFlagAlliance;
    CHECK(StepForTeam(talk, kPlanFlagAlliance) && !StepForTeam(talk, kPlanFlagHorde));
    talk.door = 18895;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None && talk.door == 18895);
    talk.flags = kPlanFlagAlliance | kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    talk.flags = kPlanFlagAlliance | kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    talk.flags = kPlanFlagAlliance | kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadParam);
    // The door is read on a gossip only: an open's own entry is the object it uses.
    PlanStep open = Step(0, 2, PlanStepKind::Open, 10, 20, 30);
    open.entry = 18895;
    open.flags = kPlanFlagHorde;
    CHECK(NormalizePlanStep(open) == PlanStepRefusal::None);
    open.door = 18895;
    CHECK(NormalizePlanStep(open) == PlanStepRefusal::BadParam);
    PlanStep useItem = Step(0, 3, PlanStepKind::UseItem);
    useItem.entry = 9240;
    useItem.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(useItem) == PlanStepRefusal::None);
    useItem.door = 18895;
    CHECK(NormalizePlanStep(useItem) == PlanStepRefusal::BadParam);
    PlanStep useOn = Step(0, 4, PlanStepKind::UseOn, 1, 2, 3);
    useOn.entry = 141832;
    useOn.item = 9240;
    useOn.flags = kPlanFlagHorde;
    CHECK(NormalizePlanStep(useOn) == PlanStepRefusal::None);
    useOn.flags = kPlanFlagHorde | kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(useOn) == PlanStepRefusal::BadParam);
    useOn.flags = kPlanFlagHorde;
    useOn.param = 1;
    CHECK(NormalizePlanStep(useOn) == PlanStepRefusal::BadParam);
    PlanStep wait = Step(0, 5, PlanStepKind::WaitObject, 1, 2, 3);
    wait.entry = 18895;
    wait.param = 1;
    wait.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(wait) == PlanStepRefusal::None);
    wait.door = 18895;
    CHECK(NormalizePlanStep(wait) == PlanStepRefusal::BadParam);
}

static void TestKinds()
{
    const char* names[] = {"move", "move_direct", "pull", "boss", "loot", "open", "use_item", "wait_object",
                           "wait_clear", "rest", "ritual", "hold", "gossip", "use_on", "quest", "portal"};
    for (const char* name : names)
    {
        PlanStepKind kind = ParsePlanStepKind(name);
        CHECK(kind != PlanStepKind::None);
        CHECK(std::string(PlanStepKindName(kind)) == name);
    }
    CHECK(ParsePlanStepKind("Move") == PlanStepKind::None);
    CHECK(ParsePlanStepKind("") == PlanStepKind::None);
}

static void TestEntries()
{
    std::vector<std::uint32_t> out;
    CHECK(ParsePlanEntries("", out) && out.empty());
    CHECK(ParsePlanEntries("  ", out) && out.empty());
    CHECK(ParsePlanEntries("4851", out) && out.size() == 1 && out[0] == 4851);
    CHECK(ParsePlanEntries("4851, 4852 ,7175", out) && out.size() == 3 && out[2] == 7175);
    CHECK(!ParsePlanEntries("4851,", out));
    CHECK(!ParsePlanEntries("4851,,4852", out));
    CHECK(!ParsePlanEntries("abc", out));
    CHECK(!ParsePlanEntries("0", out));
    CHECK(!ParsePlanEntries("-5", out));
    CHECK(!ParsePlanEntries("1234567890", out));
    std::string many;
    for (int i = 1; i <= 17; ++i)
        many += (i > 1 ? "," : "") + std::to_string(i);
    CHECK(!ParsePlanEntries(many, out));
}

static void TestNormalize()
{
    PlanStep pull = Step(0, 1, PlanStepKind::Pull);
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::MissingEntry);
    pull.entries = {4851};
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None);
    CHECK(pull.radius == kPlanDefaultPackRadius);
    CHECK(pull.timeoutS == kPlanDefaultTimeoutS);
    // #1028: a timeout_s the row left at 0 is marked as the loader's default (no cap on a patrol wait); an authored one is not.
    CHECK(pull.timeoutDefaulted);
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None && pull.timeoutDefaulted); // a second pass keeps the mark
    PlanStep own = Step(0, 7, PlanStepKind::Pull);
    own.entries = {4851};
    own.timeoutS = 240;
    CHECK(NormalizePlanStep(own) == PlanStepRefusal::None && own.timeoutS == 240 && !own.timeoutDefaulted);

    // #1028: kPlanFlagStandPullNoWalk (16777216) only on a pull row that is also a stand pull (8192).
    CHECK(kPlanFlagStandPullNoWalk == 16777216);
    PlanStep noWalk = Step(0, 8, PlanStepKind::Pull);
    noWalk.entries = {4851};
    noWalk.flags = kPlanFlagStandPull | kPlanFlagStandPullNoWalk;
    CHECK(NormalizePlanStep(noWalk) == PlanStepRefusal::None);
    noWalk.flags = kPlanFlagStandPullNoWalk; // no stand pull
    CHECK(NormalizePlanStep(noWalk) == PlanStepRefusal::BadParam);
    PlanStep noWalkBoss = Step(0, 9, PlanStepKind::Boss);
    noWalkBoss.entry = 7228;
    noWalkBoss.flags = kPlanFlagStandPull | kPlanFlagStandPullNoWalk; // a boss row
    CHECK(NormalizePlanStep(noWalkBoss) == PlanStepRefusal::BadParam);
    PlanStep noWalkMove = Step(0, 10, PlanStepKind::Move);
    noWalkMove.flags = kPlanFlagStandPullNoWalk;
    CHECK(NormalizePlanStep(noWalkMove) == PlanStepRefusal::BadParam);

    PlanStep boss = Step(0, 2, PlanStepKind::Boss);
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::MissingEntry);
    boss.entry = 7228;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::None && boss.radius == kPlanDefaultBossRadius);

    PlanStep wait = Step(0, 3, PlanStepKind::WaitObject);
    wait.entry = 124372;
    wait.param = 3;
    CHECK(NormalizePlanStep(wait) == PlanStepRefusal::BadParam);
    wait.param = 1;
    wait.timeoutS = 601;
    CHECK(NormalizePlanStep(wait) == PlanStepRefusal::BadTimeout);
    wait.timeoutS = 600;
    CHECK(NormalizePlanStep(wait) == PlanStepRefusal::None && wait.timeoutS == 600);

    PlanStep clear = Step(0, 4, PlanStepKind::WaitClear);
    CHECK(NormalizePlanStep(clear) == PlanStepRefusal::BadRadius);
    clear.radius = 101.0f;
    CHECK(NormalizePlanStep(clear) == PlanStepRefusal::BadRadius);
    clear.radius = 20.0f;
    CHECK(NormalizePlanStep(clear) == PlanStepRefusal::None);

    PlanStep move = Step(0, 5, PlanStepKind::Move, std::nanf(""), 0, 0);
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadPoint);
    PlanStep none = Step(0, 6, PlanStepKind::None);
    CHECK(NormalizePlanStep(none) == PlanStepRefusal::UnknownKind);
    PlanStep item = Step(0, 7, PlanStepKind::UseItem);
    CHECK(NormalizePlanStep(item) == PlanStepRefusal::MissingEntry);

    // The exact flag (an exact waypoint) belongs to a plain move only: on a
    // move_direct, a pull or anything else it is a row the exporter got wrong.
    PlanStep foot = Step(0, 8, PlanStepKind::Move, -293.3f, 0.5f, -58.0f);
    foot.flags = kPlanFlagExact;
    CHECK(NormalizePlanStep(foot) == PlanStepRefusal::None && (foot.flags & kPlanFlagExact));
    PlanStep hop = Step(0, 9, PlanStepKind::MoveDirect, -287.5f, 5.0f, -63.6f);
    hop.flags = kPlanFlagExact;
    CHECK(NormalizePlanStep(hop) == PlanStepRefusal::BadParam);
    PlanStep exactPull = Step(0, 10, PlanStepKind::Pull);
    exactPull.entries = {4851};
    exactPull.flags = kPlanFlagExact;
    CHECK(NormalizePlanStep(exactPull) == PlanStepRefusal::BadParam);

    // The gone-is-done flag (256) belongs to a loot or an open row only: on any other kind it is a row the exporter got wrong.
    PlanStep graveLoot = Step(0, 11, PlanStepKind::Loot, 1858.7f, 1053.8f, 8.9f);
    graveLoot.entry = 128403;
    graveLoot.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(graveLoot) == PlanStepRefusal::None && (graveLoot.flags & kPlanFlagGoneIsDone));
    PlanStep graveOpen = Step(0, 12, PlanStepKind::Open, 1858.7f, 1053.8f, 8.9f);
    graveOpen.entry = 128403;
    graveOpen.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(graveOpen) == PlanStepRefusal::None);
    // ... and a wait_object row (Shadowfang Keep's Courtyard Door 18895: the escort removes it after it was active).
    PlanStep goneWait = Step(0, 13, PlanStepKind::WaitObject, -242.58f, 2159.05f, 90.62f);
    goneWait.entry = 18895;
    goneWait.param = 1;
    goneWait.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(goneWait) == PlanStepRefusal::None && (goneWait.flags & kPlanFlagGoneIsDone));
    PlanStep goneWaitClear = Step(0, 13, PlanStepKind::WaitClear, 1.0f, 2.0f, 3.0f);
    goneWaitClear.radius = 10.0f;
    goneWaitClear.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(goneWaitClear) == PlanStepRefusal::BadParam);
    PlanStep goneWaitBadState = goneWait;
    goneWaitBadState.param = 3;
    CHECK(NormalizePlanStep(goneWaitBadState) == PlanStepRefusal::BadParam);
    PlanStep goneMove = Step(0, 14, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    goneMove.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(goneMove) == PlanStepRefusal::BadParam);
    PlanStep gonePull = Step(0, 15, PlanStepKind::Pull);
    gonePull.entries = {7286};
    gonePull.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(gonePull) == PlanStepRefusal::BadParam);
    PlanStep goneBoss = Step(0, 16, PlanStepKind::Boss);
    goneBoss.entry = 7271;
    goneBoss.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(goneBoss) == PlanStepRefusal::BadParam);

    // gossip: the NPC's entry and the option the way `.bot cmd gossip` counts it (1 at the top, at most 15). The flags
    // a gossip reads are the team flags (2/4, a door row per team), dead-is-done (512) and skip-unreachable (4096); any
    // other one is refused, not ignored; the exact flag is refused as on any step that is not a move.
    PlanStep talk = Step(0, 13, PlanStepKind::Gossip, 1877.5f, 1199.6f, 8.9f);
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::MissingEntry);
    talk.entry = 7607;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadParam); // param 0: no option
    talk.param = 16;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadParam);
    talk.param = 1;
    talk.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    CHECK(StepForTeam(talk, kPlanFlagAlliance) && !StepForTeam(talk, kPlanFlagHorde));
    talk.flags = kPlanFlagHorde;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None && StepForTeam(talk, kPlanFlagHorde));
    talk.flags = kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None && (talk.flags & kPlanFlagDeadNpcIsDone));
    talk.flags = kPlanFlagDeadNpcIsDone | kPlanFlagAlliance;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    talk.flags = kPlanFlagSkipUnreachable | kPlanFlagHorde;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None && (talk.flags & kPlanFlagSkipUnreachable));
    talk.flags = kPlanFlagDeadNpcIsDone | kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadParam);
    talk.flags = 128; // reserved
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadParam);
    talk.flags = 0;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None && talk.timeoutS == kPlanDefaultTimeoutS);
    // no_defer (1024, kPlanFlagNoDefer): a pull row keeps the run leader's pause for a pack not reachable from this
    // floor (DungeonRunPolicy.h PullMayBeDeferred); on any other kind it is refused (the gossip refuses every other flag).
    CHECK(kPlanFlagNoDefer == 1024);
    PlanStep keepPull = Step(0, 23, PlanStepKind::Pull);
    keepPull.entries = {7286};
    keepPull.flags = kPlanFlagNoDefer;
    CHECK(NormalizePlanStep(keepPull) == PlanStepRefusal::None && (keepPull.flags & kPlanFlagNoDefer));
    PlanStep keepBoss = Step(0, 24, PlanStepKind::Boss);
    keepBoss.entry = 7271;
    keepBoss.flags = kPlanFlagNoDefer;
    CHECK(NormalizePlanStep(keepBoss) == PlanStepRefusal::BadParam);
    PlanStep keepMove = Step(0, 25, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    keepMove.flags = kPlanFlagNoDefer;
    CHECK(NormalizePlanStep(keepMove) == PlanStepRefusal::BadParam);
    talk.flags = kPlanFlagNoDefer;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadParam);
    // skip_unreachable (4096, kPlanFlagSkipUnreachable): a boss row keeps it (Stormwrought Ruins' Eldermaw 62661 swims a
    // pool whose bed navmesh is cut off from the shore), and a gossip door row (its opener gone with the door shut);
    // on any other kind it is refused.
    CHECK(kPlanFlagSkipUnreachable == 4096);
    PlanStep skipBoss = Step(0, 26, PlanStepKind::Boss);
    skipBoss.entry = 62661;
    skipBoss.flags = kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(skipBoss) == PlanStepRefusal::None && (skipBoss.flags & kPlanFlagSkipUnreachable));
    PlanStep skipGossip = Step(0, 29, PlanStepKind::Gossip, 1.0f, 2.0f, 3.0f);
    skipGossip.entry = 7607;
    skipGossip.param = 1;
    skipGossip.flags = kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(skipGossip) == PlanStepRefusal::None);
    PlanStep skipPull = Step(0, 27, PlanStepKind::Pull);
    skipPull.entries = {62648};
    skipPull.flags = kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(skipPull) == PlanStepRefusal::BadParam);
    PlanStep skipMove = Step(0, 28, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    skipMove.flags = kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(skipMove) == PlanStepRefusal::BadParam);
    talk.flags = 0;
    // The flag belongs to a gossip row only: on any other kind it is a row the exporter got wrong, refused, not ignored.
    CHECK(kPlanFlagDeadNpcIsDone == 512);
    PlanStep deadMove = Step(0, 20, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    deadMove.flags = kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(deadMove) == PlanStepRefusal::BadParam);
    PlanStep deadPull = Step(0, 21, PlanStepKind::Pull);
    deadPull.entries = {7286};
    deadPull.flags = kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(deadPull) == PlanStepRefusal::BadParam);
    PlanStep deadLoot = Step(0, 22, PlanStepKind::Loot);
    deadLoot.entry = 128403;
    deadLoot.flags = kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(deadLoot) == PlanStepRefusal::BadParam);
    PlanStep deadHold = Step(0, 23, PlanStepKind::Hold);
    deadHold.entries = {7604};
    deadHold.flags = kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(deadHold) == PlanStepRefusal::BadParam);
    PlanStep deadUse = Step(0, 24, PlanStepKind::UseOn, 1650.9f, 1171.9f, 10.9f);
    deadUse.entry = 141832;
    deadUse.item = 9240;
    deadUse.flags = kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(deadUse) == PlanStepRefusal::BadParam);
    talk.param = 15;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::None);
    talk.timeoutS = 601;
    CHECK(NormalizePlanStep(talk) == PlanStepRefusal::BadTimeout);
    DungeonPlanTable talks;
    CHECK(talks.AddPlan("zulfarrak", 209));
    PlanStep row = Step(15, 1, ParsePlanStepKind("gossip"), 1877.5f, 1199.6f, 8.9f);
    CHECK(talks.AddStep("zulfarrak", row) == PlanStepRefusal::MissingEntry);
    row.entry = 7607;
    row.param = 1;
    CHECK(talks.AddStep("zulfarrak", row) == PlanStepRefusal::None);
    CHECK(std::string(PlanStepRowKindName(row)) == "gossip");

    // use_on: item `item` used ON game object `entry` at x,y,z (Zul'Farrak's gong 141832 with the Mallet 9240). The
    // object, the item and the point are required; only the team flags (2/4) are read, so any other flag or a param is
    // refused, not ignored. Appended at the end of the enum: the ids of the older kinds do not move.
    CHECK(static_cast<int>(PlanStepKind::UseOn) == static_cast<int>(PlanStepKind::Gossip) + 1);
    CHECK(ParsePlanStepKind("use_on") == PlanStepKind::UseOn && std::string(PlanStepKindName(PlanStepKind::UseOn)) == "use_on");
    PlanStep gong = Step(9, 10, PlanStepKind::UseOn, 1650.9f, 1171.9f, 10.9f);
    gong.item = 9240;
    CHECK(NormalizePlanStep(gong) == PlanStepRefusal::MissingEntry); // no object
    gong.entry = 141832;
    gong.item = 0;
    CHECK(NormalizePlanStep(gong) == PlanStepRefusal::MissingEntry); // no item
    gong.item = 9240;
    PlanStep nowhere = gong;
    nowhere.x = nowhere.y = nowhere.z = 0.0f;
    CHECK(NormalizePlanStep(nowhere) == PlanStepRefusal::BadPoint);
    PlanStep flagged = gong;
    flagged.flags = kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(flagged) == PlanStepRefusal::BadParam);
    flagged.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(flagged) == PlanStepRefusal::None);
    flagged.flags = kPlanFlagHorde;
    CHECK(NormalizePlanStep(flagged) == PlanStepRefusal::None);
    flagged.flags = kPlanFlagAlliance | kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(flagged) == PlanStepRefusal::BadParam);
    flagged.flags = 0;
    PlanStep withParam = gong;
    withParam.param = 1;
    CHECK(NormalizePlanStep(withParam) == PlanStepRefusal::BadParam);
    CHECK(NormalizePlanStep(gong) == PlanStepRefusal::None && gong.timeoutS == kPlanDefaultTimeoutS);
    CHECK(talks.AddPlan("zf2", 209));
    PlanStep gongRow = Step(9, 10, ParsePlanStepKind("use_on"), 1650.9f, 1171.9f, 10.9f);
    gongRow.entry = 141832;
    gongRow.item = 9240;
    CHECK(talks.AddStep("zf2", gongRow) == PlanStepRefusal::None);
    CHECK(std::string(PlanStepRowKindName(gongRow)) == "use_on");

    // move_hop_exact: a MoveDirect with exactLaunch, and back to its text.
    PlanStepKind kind = PlanStepKind::None;
    bool exactLaunch = false, openProof = false;
    ParsePlanStepRowKind("move_hop_exact", kind, exactLaunch, openProof);
    CHECK(kind == PlanStepKind::MoveDirect && exactLaunch && !openProof);
    PlanStep landing = Step(0, 11, kind, -287.5f, 5.0f, -63.6f);
    landing.exactLaunch = exactLaunch;
    CHECK(NormalizePlanStep(landing) == PlanStepRefusal::None);
    CHECK(std::string(PlanStepRowKindName(landing)) == "move_hop_exact");
    CHECK(std::string(PlanStepKindName(landing.kind)) == "move_direct");
    ParsePlanStepRowKind("move_direct", kind, exactLaunch, openProof);
    CHECK(kind == PlanStepKind::MoveDirect && !exactLaunch && !openProof);
    ParsePlanStepRowKind("move", kind, exactLaunch, openProof);
    CHECK(kind == PlanStepKind::Move && !exactLaunch && !openProof);
    // exactLaunch on anything but a MoveDirect is refused.
    PlanStep wrong = Step(0, 12, PlanStepKind::Move, 1, 1, 1);
    wrong.exactLaunch = true;
    CHECK(NormalizePlanStep(wrong) == PlanStepRefusal::BadParam);
    // Fail closed: the kind-only parser (all a module before exact waypoints has)
    // does not know the text, so that loader skips the row as UnknownKind.
    CHECK(ParsePlanStepKind("move_hop_exact") == PlanStepKind::None);
    DungeonPlanTable old;
    CHECK(old.AddPlan("wailing_caverns", 43));
    PlanStep oldRow = Step(10, 4, ParsePlanStepKind("move_hop_exact"), -287.5f, 5.0f, -63.6f);
    CHECK(old.AddStep("wailing_caverns", oldRow) == PlanStepRefusal::UnknownKind);
}

static void TestTable()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("uldaman", 70));
    CHECK(!table.AddPlan("uldaman", 70));
    CHECK(!table.AddPlan("", 70));
    CHECK(!table.AddPlan("zero", 0));
    CHECK(table.AddLeg("uldaman", 1, "revelosh"));
    CHECK(table.AddLeg("uldaman", 0, "baelog"));
    CHECK(!table.AddLeg("uldaman", 0, "again"));
    CHECK(!table.AddLeg("nope", 0, "x"));

    PlanStep pull = Step(1, 2, PlanStepKind::Pull, -281.8f, 163.8f, -47.3f);
    pull.entries = {4851, 4852};
    CHECK(table.AddStep("uldaman", pull) == PlanStepRefusal::None);
    CHECK(table.AddStep("uldaman", Step(1, 1, PlanStepKind::Move, -286.7f, 143.2f, -47.2f)) == PlanStepRefusal::None);
    CHECK(table.AddStep("uldaman", Step(0, 9, PlanStepKind::Move, -236.5f, 54.9f, -46.0f)) == PlanStepRefusal::None);
    CHECK(table.AddStep("uldaman", Step(0, 9, PlanStepKind::Rest)) == PlanStepRefusal::Duplicate);
    CHECK(table.AddStep("other", Step(0, 1, PlanStepKind::Rest)) == PlanStepRefusal::UnknownPlan);
    CHECK(std::string(PlanStepRefusalName(PlanStepRefusal::BadEntries)) == "BadEntries");
    CHECK(std::string(PlanStepRefusalName(PlanStepRefusal::Duplicate)) == "Duplicate");

    // Nothing is readable before the seal.
    CHECK(table.Find("uldaman") == nullptr);
    CHECK(table.PlansOnMap(70).empty());
    table.Seal();
    CHECK(table.AddStep("uldaman", Step(2, 1, PlanStepKind::Rest)) == PlanStepRefusal::Sealed);
    CHECK(!table.AddPlan("late", 1));

    const DungeonPlan* plan = table.Find("uldaman");
    CHECK(plan && plan->map == 70 && plan->steps.size() == 3);
    // Run order: leg, then seq.
    CHECK(plan->steps[0].leg == 0 && plan->steps[0].seq == 9);
    CHECK(plan->steps[1].leg == 1 && plan->steps[1].seq == 1);
    CHECK(plan->steps[2].kind == PlanStepKind::Pull);
    CHECK(plan->LegName(0) == "baelog" && plan->LegName(1) == "revelosh" && plan->LegName(7).empty());
    CHECK(table.PlansOnMap(70).size() == 1 && table.PlansOnMap(1).empty());
    CHECK(table.StepCount() == 3 && table.PlanCount() == 1 && table.All().size() == 1);
}

static void TestStepLabel()
{
    // The row's comment is the dashboard's step label: clipped at kPlanMaxLabel bytes, never inside a UTF-8 character.
    CHECK(PlanStepLabel("") == "");
    CHECK(PlanStepLabel(std::string(kPlanMaxLabel, 'c')) == std::string(kPlanMaxLabel, 'c'));
    CHECK(PlanStepLabel(std::string(kPlanMaxLabel + 40, 'c')).size() == kPlanMaxLabel);
    CHECK(PlanStepLabel(std::string(kPlanMaxLabel - 1, 'x') + "\xC3\xA9").size() == kPlanMaxLabel - 1);

    DungeonPlanTable table;
    CHECK(table.AddPlan("onyxias_lair", 249));
    PlanStep step = Step(0, 1, PlanStepKind::Move, -80.0f, -211.4f, -83.0f);
    step.label = std::string(kPlanMaxLabel + 40, 'L');
    CHECK(table.AddStep("onyxias_lair", step) == PlanStepRefusal::None);
    table.Seal();
    const DungeonPlan* plan = table.Find("onyxias_lair");
    CHECK(plan && plan->steps.size() == 1 && plan->steps[0].label.size() == kPlanMaxLabel);
}

static void TestLaterOwner()
{
    DungeonPlan plan;
    PlanStep a = Step(0, 1, PlanStepKind::Pull, 0, 0, 0);
    a.entries = {100};
    a.radius = 10;
    PlanStep b = Step(0, 2, PlanStepKind::Move, 50, 0, 0);
    PlanStep c = Step(0, 3, PlanStepKind::Pull, 60, 0, 0);
    c.entries = {100, 101};
    c.radius = 10;
    PlanStep d = Step(0, 4, PlanStepKind::Boss, 100, 0, 0);
    d.entry = 200;
    d.entries = {201};
    d.radius = 30;
    plan.steps = {a, b, c, d};
    // From step 0: a unit of 100 at the second pack belongs to step 2.
    CHECK(OwnedByLaterStep(plan, 0, 100, 62, 0, 0));
    // Its own pack is not "later".
    CHECK(!OwnedByLaterStep(plan, 0, 100, 1, 0, 0));
    // From step 2 the first pack is behind us.
    CHECK(!OwnedByLaterStep(plan, 2, 100, 1, 0, 0));
    // Boss and its listed adds.
    CHECK(OwnedByLaterStep(plan, 0, 200, 110, 0, 0));
    CHECK(OwnedByLaterStep(plan, 2, 201, 90, 0, 0));
    CHECK(!OwnedByLaterStep(plan, 0, 999, 60, 0, 0));
    CHECK(!OwnedByLaterStep(plan, 3, 200, 100, 0, 0));
    // A later step for the other team owns nothing for this party.
    plan.steps[2].flags = kPlanFlagHorde;
    CHECK(OwnedByLaterStep(plan, 0, 100, 62, 0, 0));
    CHECK(OwnedByLaterStep(plan, 0, 100, 62, 0, 0, kPlanFlagHorde));
    CHECK(!OwnedByLaterStep(plan, 0, 100, 62, 0, 0, kPlanFlagAlliance));
}

static void TestOtherOwner()
{
    DungeonPlan plan;
    PlanStep a = Step(0, 1, PlanStepKind::Pull, 0, 0, 0);
    a.entries = {100};
    a.radius = 10;
    PlanStep b = Step(0, 2, PlanStepKind::Move, 50, 0, 0);
    PlanStep c = Step(0, 3, PlanStepKind::Pull, 60, 0, 0);
    c.entries = {100, 101};
    c.radius = 10;
    plan.steps = {a, b, c};
    // From step 0: the second pack's unit is another step's, earlier or later.
    CHECK(OwnedByOtherStep(plan, 0, 100, 62, 0, 0));
    CHECK(!OwnedByOtherStep(plan, 2, 100, 62, 0, 0));
    // ... and the first pack's unit from step 2 (an earlier step).
    CHECK(OwnedByOtherStep(plan, 2, 100, 1, 0, 0));
    CHECK(!OwnedByOtherStep(plan, 0, 100, 1, 0, 0));
    // The step itself is skipped.
    CHECK(!OwnedByOtherStep(plan, 0, 100, 0, 0, 0));
    CHECK(!OwnedByOtherStep(plan, 2, 101, 60, 0, 0));
    // A step for the other team owns nothing for this party (an unknown team sees every step).
    plan.steps[2].flags = kPlanFlagHorde;
    CHECK(OwnedByOtherStep(plan, 0, 100, 62, 0, 0));
    CHECK(OwnedByOtherStep(plan, 0, 100, 62, 0, 0, kPlanFlagHorde));
    CHECK(!OwnedByOtherStep(plan, 0, 100, 62, 0, 0, kPlanFlagAlliance));
}

static void TestLongHops()
{
    DungeonPlan plan;
    plan.steps = {Step(0, 1, PlanStepKind::Move, 0, 0, 0), Step(0, 2, PlanStepKind::Rest),
                  Step(0, 3, PlanStepKind::Move, 50, 0, 0), Step(0, 4, PlanStepKind::MoveDirect, 130, 0, 0)};
    CHECK(CountLongHops(plan, 60.0f) == 1);
    CHECK(CountLongHops(plan, 100.0f) == 0);
}

// Issue #999 item 5: the plan-wide unit lists (ai_dungeon_plan cc_priority,
// cc_always, kill_first, cc_never) and their ranks.
static void TestPlanUnits()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("zulfarrak", 209));
    CHECK(!table.SetUnits("nope", "", "", "", ""));
    std::string keptError;
    CHECK(!table.SetUnits("zulfarrak", "5650,x", "7246", "", "", keptError)); // bad list alone dropped, the rest stored
    CHECK(keptError.find("cc_priority") != std::string::npos);
    CHECK(keptError.find("cc_always") == std::string::npos);

    table.Seal();
    const DungeonPlan* kept = table.Find("zulfarrak");
    CHECK(kept && kept->ccPriority.empty() && kept->ccAlways.size() == 1 && kept->ccAlways.front() == 7246 &&
        kept->killFirst.empty() && kept->ccNever.empty());
    CHECK(!table.SetUnits("zulfarrak", "", "", "", "")); // sealed
}

static void TestPlanUnitsRanks()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("zulfarrak", 209));
    CHECK(!table.SetUnits("zulfarrak", "", "", "", "5650,x")); // cc_never is a list too: dropped by itself
    CHECK(table.SetUnits("zulfarrak", "5650,7247,7246,5648", "5650,7246,9999", "8179,5650,7247", "7246,5648"));
    table.Seal();
    CHECK(!table.SetUnits("zulfarrak", "", "", "", ""));
    const DungeonPlan* plan = table.Find("zulfarrak");
    CHECK(plan && plan->ccPriority.size() == 4 && plan->killFirst.size() == 3);
    // cc_always first in its own order (5650, 7246, 9999), then the
    // cc_priority entries it does not list (7247, 5648).
    CHECK(plan->CcRank(5650) == 0 && plan->CcRank(7246) == 1 && plan->CcRank(9999) == 2);
    CHECK(plan->CcRank(7247) == 3 && plan->CcRank(5648) == 4);
    CHECK(plan->CcRank(1) == -1);
    // Zul'Farrak's owner values: the Shadowhunter always first.
    DungeonPlan zf;
    zf.ccPriority = {7247, 5648, 7246};
    zf.ccAlways = {7246};
    CHECK(zf.CcRank(7246) == 0 && zf.CcRank(7247) == 1 && zf.CcRank(5648) == 2);
    CHECK(plan->KillFirstRank(8179) == 0 && plan->KillFirstRank(7247) == 2 && plan->KillFirstRank(7246) == -1);
    // cc_never names the entries the automatic crowd control leaves alone.
    CHECK(plan->ccNever.size() == 2 && plan->CcNever(7246) && plan->CcNever(5648));
    CHECK(!plan->CcNever(5650) && !plan->CcNever(1));

    // No lists (the columns' default ''): nothing ranked.
    DungeonPlanTable bare;
    CHECK(bare.AddPlan("u", 70) && bare.SetUnits("u", "", "", "", ""));
    bare.Seal();
    CHECK(bare.Find("u")->CcRank(5650) == -1 && bare.Find("u")->KillFirstRank(8179) == -1 &&
        !bare.Find("u")->CcNever(5650));
}

// One bad plan list must not drop the other three: each list is parsed on
// its own, a list past kPlanMaxEntries keeps its first entries, and every
// dropped or cut list is named in the error.
static void TestPlanListsFailOnTheirOwn()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("zul_gurub", 309));
    std::string prio;
    for (int i = 1; i <= 19; ++i)
        prio += (i > 1 ? "," : "") + std::to_string(1000 + i);
    std::string error;
    CHECK(!table.SetUnits("zul_gurub", prio, "", "8179,5650", "", error)); // cut, still stored
    CHECK(error.find("plan 'zul_gurub'") != std::string::npos);
    CHECK(error.find("cc_priority") != std::string::npos);
    CHECK(error.find("19") != std::string::npos);
    CHECK(error.find("kill_first") == std::string::npos);
    table.Seal();
    const DungeonPlan* zg = table.Find("zul_gurub");
    CHECK(zg && zg->ccPriority.size() == kPlanMaxEntries && zg->ccPriority.front() == 1001 &&
        zg->ccPriority.back() == 1016);
    CHECK(zg->killFirst.size() == 2 && zg->KillFirstRank(8179) == 0 && zg->KillFirstRank(5650) == 1);

    DungeonPlanTable bad;
    CHECK(bad.AddPlan("u", 70));
    std::string badError;
    CHECK(!bad.SetUnits("u", "5650,7247", "", "5650,x", "", badError)); // kill_first dropped by itself
    CHECK(badError.find("kill_first") != std::string::npos);
    CHECK(badError.find("cc_priority") == std::string::npos);
    bad.Seal();
    const DungeonPlan* u = bad.Find("u");
    CHECK(u && u->ccPriority.size() == 2 && u->killFirst.empty());
}

// Issue #783: the plan's must-interrupt spell list (`ai_dungeon_plan`.`interrupt_spells`).
static void TestInterruptSpells()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("wailing_caverns", 43));
    std::string ignored;
    CHECK(!table.SetInterruptSpells("nope", "5187", ignored)); // unknown plan
    std::string error;
    CHECK(!table.SetInterruptSpells("wailing_caverns", "5187,x", error)); // dropped by itself
    CHECK(error.find("interrupt_spells") != std::string::npos);
    CHECK(table.SetInterruptSpells("wailing_caverns", "5187,700", error));
    CHECK(error.empty());
    table.Seal();
    const DungeonPlan* plan = table.Find("wailing_caverns");
    CHECK(plan && plan->interruptSpells.size() == 2 && plan->interruptSpells[0] == 5187 &&
        plan->interruptSpells[1] == 700);
    std::string sealed;
    CHECK(!table.SetInterruptSpells("wailing_caverns", "", sealed)); // sealed

    // The column's default '' is no list.
    DungeonPlanTable bare;
    CHECK(bare.AddPlan("u", 70) && bare.SetInterruptSpells("u", "", error));
    bare.Seal();
    CHECK(bare.Find("u")->interruptSpells.empty());
}


static void TestBossEntries()
{
    // The entries of the plans' boss steps, per map: the run's own boss list,
    // which the telemetry ranks 'b' (five-man bosses carry creature rank 1).
    DungeonPlanTable table;
    CHECK(table.AddPlan("uldaman", 70));
    CHECK(table.AddPlan("wailing_caverns", 43));
    PlanStep baelog = Step(0, 12, PlanStepKind::Boss, -353.0f, 117.2f, -44.4f);
    baelog.entry = 6906;
    baelog.entries = {6907, 6908};  // killed first, but not the step's boss
    CHECK(table.AddStep("uldaman", baelog) == PlanStepRefusal::None);
    PlanStep pull = Step(0, 13, PlanStepKind::Pull, -281.8f, 163.8f, -47.3f);
    pull.entries = {4851, 4852};
    CHECK(table.AddStep("uldaman", pull) == PlanStepRefusal::None);
    PlanStep open = Step(0, 14, PlanStepKind::Open, -230.0f, 160.0f, -45.0f);
    open.entry = 124371;  // an object step's entry is no boss
    CHECK(table.AddStep("uldaman", open) == PlanStepRefusal::None);
    PlanStep cobrahn = Step(4, 8, PlanStepKind::Boss, -151.1f, 414.4f, -72.6f);
    cobrahn.entry = 3669;
    CHECK(table.AddStep("wailing_caverns", cobrahn) == PlanStepRefusal::None);

    CHECK(!table.IsBossEntry(70, 6906));  // nothing before the seal
    table.Seal();
    CHECK(table.IsBossEntry(70, 6906));
    CHECK(table.IsBossEntry(43, 3669));
    CHECK(!table.IsBossEntry(43, 6906));  // another map's boss
    CHECK(!table.IsBossEntry(70, 6907) && !table.IsBossEntry(70, 6908));  // a boss step's adds
    CHECK(!table.IsBossEntry(70, 4851));  // a pull's member
    CHECK(!table.IsBossEntry(70, 124371));  // another kind of step's entry
    CHECK(!table.IsBossEntry(70, 0) && !table.IsBossEntry(0, 0));
}

static void TestBossRows()
{
    // ai_dungeon_boss rows: bosses no boss step names (Kresh 3653 is skipped, Mutanus 3654 is an event), in the
    // same (map, entry) set as the boss steps' entries.
    DungeonPlanTable table;
    CHECK(table.AddPlan("wailing_caverns", 43));
    PlanStep cobrahn = Step(4, 8, PlanStepKind::Boss, -151.1f, 414.4f, -72.6f);
    cobrahn.entry = 3669;
    CHECK(table.AddStep("wailing_caverns", cobrahn) == PlanStepRefusal::None);
    CHECK(table.AddBoss(43, 3653));
    CHECK(table.AddBoss(43, 3654));
    CHECK(table.AddBoss(43, 3669));   // also a boss step: one key, no harm
    CHECK(!table.AddBoss(43, 3653));  // the primary key: first row wins
    CHECK(!table.AddBoss(0, 3653) && !table.AddBoss(43, 0));
    CHECK(!table.IsBossEntry(43, 3653));  // nothing before the seal
    table.Seal();
    CHECK(!table.AddBoss(43, 3671));  // loading only
    CHECK(table.IsBossEntry(43, 3653) && table.IsBossEntry(43, 3654) && table.IsBossEntry(43, 3669));
    CHECK(!table.IsBossEntry(43, 3671));
    CHECK(!table.IsBossEntry(70, 3653));  // another map
    CHECK(table.BossCount() == 3);
}

// The Codex review of d7aca6b5: the run leader's deferral gate cannot see ai_boss_tactic, so the load joins each boss
// step's tactic rows (keyed on the plan's map and the step's boss or one of its entries) into PlanStep::tacticEntries.
static void TestBossStepsJoinTheirTacticSubjects()
{
    BossTacticTable tactics;
    auto row = [](std::uint32_t map, std::uint32_t boss, BossTacticKind kind, std::uint32_t target, std::uint32_t spell,
        float param)
    {
        BossTacticRow r;
        r.map = map;
        r.bossEntry = boss;
        r.kind = kind;
        r.targetEntry = target;
        r.spellId = spell;
        r.param = param;
        return r;
    };
    CHECK(tactics.Add(row(70, 100, BossTacticKind::KillFirst, 555, 0, 0)));
    CHECK(tactics.Add(row(70, 101, BossTacticKind::Interrupt, 0, 7, 0))); // the caster: the add 101 itself
    CHECK(tactics.Add(row(70, 100, BossTacticKind::Behind, 0, 0, 5)));     // the boss itself
    CHECK(tactics.Add(row(71, 100, BossTacticKind::KillFirst, 777, 0, 0))); // another map
    CHECK(tactics.Add(row(70, 101, BossTacticKind::KillFirst, 555, 0, 0))); // 555 again, through the add: once
    DungeonPlanTable table;
    CHECK(table.AddPlan("p", 70));
    CHECK(table.AddPlan("q", 71)); // the same boss on map 71: that map's rows only
    PlanStep other = Step(0, 1, PlanStepKind::Boss);
    other.entry = 100;
    CHECK(table.AddStep("q", other) == PlanStepRefusal::None);
    PlanStep boss = Step(0, 2, PlanStepKind::Boss);
    boss.entry = 100;
    boss.entries = {101};
    CHECK(table.AddStep("p", boss) == PlanStepRefusal::None);
    PlanStep pull = Step(0, 1, PlanStepKind::Pull);
    pull.entries = {555};
    CHECK(table.AddStep("p", pull) == PlanStepRefusal::None);
    CHECK(table.JoinBossTactics(tactics) == 0); // the tactic table not sealed yet: nothing
    tactics.Seal();
    CHECK(table.JoinBossTactics(tactics) == 4); // p: 555, 101, 100 (555 once); q: 777
    table.Seal();
    CHECK(table.JoinBossTactics(tactics) == 0); // after the plans' seal: nothing
    const DungeonPlan* q = table.Find("q");
    CHECK(q && q->steps.size() == 1);
    std::vector<std::uint32_t> got71 = q->steps[0].tacticEntries;
    std::sort(got71.begin(), got71.end());
    CHECK((got71 == std::vector<std::uint32_t>{777}));
    // A table sealed before any join stays as it was.
    DungeonPlanTable late;
    CHECK(late.AddPlan("p", 70));
    CHECK(late.AddStep("p", boss) == PlanStepRefusal::None);
    late.Seal();
    CHECK(late.JoinBossTactics(tactics) == 0 && late.Find("p")->steps[0].tacticEntries.empty());
    const DungeonPlan* p = table.Find("p");
    CHECK(p && p->steps.size() == 2 && p->steps[0].kind == PlanStepKind::Pull && p->steps[0].tacticEntries.empty());
    // In entry order whatever order the rows came in (the add's rows first here): a reload reading the same rows in
    // another order is no change (DungeonPlanReloadPolicy.h SamePlanStep compares the lists).
    CHECK((p->steps[1].tacticEntries == std::vector<std::uint32_t>{100, 101, 555}));
}

// open_proof (a use of object `entry` done by a spawned proof object, or with
// kPlanFlagProofCreature a living creature, of the one entry in `entries`
// within `radius` of x,y,z): the kind text parses to Open with openProof set,
// and NormalizePlanStep takes the row only under its own rules. The
// proof-creature flag is the next free bit (2048): 1024 is kPlanFlagNoDefer
// (a pull only) on this line, kept as it is.
static PlanStep StatueProofStep()
{
    PlanStep s = Step(0, 100, PlanStepKind::Open, -515.553f, 95.2582f, -148.74f);
    s.entry = 148830;
    s.entries = {148883};
    s.radius = 10.0f;
    s.openProof = true;
    return s;
}

static void TestOpenProofRowParses()
{
    PlanStepKind kind = PlanStepKind::None;
    bool exact = true, proof = false;
    ParsePlanStepRowKind("open_proof", kind, exact, proof);
    CHECK(kind == PlanStepKind::Open && !exact && proof);
    ParsePlanStepRowKind("open", kind, exact, proof);
    CHECK(kind == PlanStepKind::Open && proof == false);
    PlanStep statue = StatueProofStep();
    CHECK(std::string(PlanStepRowKindName(statue)) == "open_proof");
    PlanStep plain = Step(0, 101, PlanStepKind::Open, 1.0f, 2.0f, 3.0f);
    plain.entry = 124371;
    CHECK(std::string(PlanStepRowKindName(plain)) == "open");
}

static void TestOpenProofIsNoPlainKind()
{
    // The kind-only parser (all an old module has) does not know the text, so
    // that loader refuses the row as UnknownKind instead of loading it as a
    // plain open.
    CHECK(ParsePlanStepKind("open_proof") == PlanStepKind::None);
    DungeonPlanTable old;
    CHECK(old.AddPlan("sunken_temple", 109));
    PlanStep oldRow = Step(0, 200, ParsePlanStepKind("open_proof"), -515.553f, 95.2582f, -148.74f);
    CHECK(old.AddStep("sunken_temple", oldRow) == PlanStepRefusal::UnknownKind);
}

static void TestOpenProofNormalize()
{
    PlanStep good = StatueProofStep();
    CHECK(NormalizePlanStep(good) == PlanStepRefusal::None);
    CHECK(good.timeoutS == kPlanDefaultTimeoutS);
    PlanStep noEntry = StatueProofStep();
    noEntry.entry = 0;
    CHECK(NormalizePlanStep(noEntry) == PlanStepRefusal::MissingEntry);
    PlanStep noProof = StatueProofStep();
    noProof.entries.clear();
    CHECK(NormalizePlanStep(noProof) == PlanStepRefusal::MissingEntry);
    PlanStep twoProof = StatueProofStep();
    twoProof.entries = {148883, 148884};
    CHECK(NormalizePlanStep(twoProof) == PlanStepRefusal::BadEntries);
    PlanStep flat = StatueProofStep();
    flat.radius = 0.0f;
    CHECK(NormalizePlanStep(flat) == PlanStepRefusal::BadRadius);
    PlanStep wide = StatueProofStep();
    wide.radius = kPlanMaxProofRadius + 0.5f;
    CHECK(NormalizePlanStep(wide) == PlanStepRefusal::BadRadius);
    PlanStep noPoint = StatueProofStep();
    noPoint.x = noPoint.y = noPoint.z = 0.0f;
    CHECK(NormalizePlanStep(noPoint) == PlanStepRefusal::BadPoint);
    PlanStep withParam = StatueProofStep();
    withParam.param = 1;
    CHECK(NormalizePlanStep(withParam) == PlanStepRefusal::BadParam);
    PlanStep badFlag = StatueProofStep();
    badFlag.flags = 256;
    CHECK(NormalizePlanStep(badFlag) == PlanStepRefusal::BadParam);
    PlanStep reserved = StatueProofStep();
    reserved.flags = 128;
    CHECK(NormalizePlanStep(reserved) == PlanStepRefusal::BadParam);
    PlanStep itself = StatueProofStep();
    itself.entries = {148830};
    CHECK(NormalizePlanStep(itself) == PlanStepRefusal::BadParam);
    PlanStep withTimeout = StatueProofStep();
    withTimeout.timeoutS = 30;
    CHECK(NormalizePlanStep(withTimeout) == PlanStepRefusal::BadTimeout);
    // A creature of the same number is not the used object itself.
    PlanStep creatureSame = StatueProofStep();
    creatureSame.entries = {148830};
    creatureSame.flags = kPlanFlagProofCreature;
    CHECK(NormalizePlanStep(creatureSame) == PlanStepRefusal::None);
    // openProof on anything but an open is a row the exporter got wrong.
    PlanStep wrongKind = Step(0, 201, PlanStepKind::Pull);
    wrongKind.entries = {4851};
    wrongKind.openProof = true;
    CHECK(NormalizePlanStep(wrongKind) == PlanStepRefusal::BadParam);
}

static void TestProofCreatureFlagOnlyOnOpenProof()
{
    PlanStep open = Step(0, 202, PlanStepKind::Open, 1.0f, 2.0f, 3.0f);
    open.entry = 124371;
    open.flags = kPlanFlagProofCreature;
    CHECK(NormalizePlanStep(open) == PlanStepRefusal::BadParam);
    PlanStep pull = Step(0, 203, PlanStepKind::Pull);
    pull.entries = {7286};
    pull.flags = kPlanFlagProofCreature;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::BadParam);
    // The pull's own 1024 (kPlanFlagNoDefer) is untouched by the proof rules.
    PlanStep keepPull = Step(0, 204, PlanStepKind::Pull);
    keepPull.entries = {7286};
    keepPull.flags = kPlanFlagNoDefer;
    CHECK(NormalizePlanStep(keepPull) == PlanStepRefusal::None);
}

static void TestStandPullFlagOnBossAndPull()
{
    CHECK(kPlanFlagStandPull == 8192);
    PlanStep boss = Step(0, 30, PlanStepKind::Boss);
    boss.entry = 62661;
    boss.flags = kPlanFlagStandPull;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::None && (boss.flags & kPlanFlagStandPull));
    PlanStep pull = Step(0, 31, PlanStepKind::Pull);
    pull.entries = {62648};
    pull.flags = kPlanFlagStandPull;
    pull.param = 0; // the run leader's own clearance
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None && pull.param == 0);
    pull.param = kPlanMaxStandPullClear; // 60: the ceiling itself is accepted
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None && pull.param == kPlanMaxStandPullClear);
    pull.param = kPlanMaxStandPullClear + 1;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::BadParam);
    pull.param = 35; // the clearance in yd
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None && (pull.flags & kPlanFlagStandPull) && pull.param == 35);
    // A boss row's param is not read: unchanged by the pull row's bound.
    boss.param = kPlanMaxStandPullClear + 1;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::None);
    PlanStep move = Step(0, 32, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagStandPull;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
}

// kPlanFlagStealthBait (2147483648): only a pull row that is also a stand pull (8192) with timeout_s in 60..600.
static void TestStealthBaitFlag()
{
    CHECK(kPlanFlagStealthBait == 2147483648);
    CHECK((kPlanFlagStealthBait & (kPlanFlagStandPull | kPlanFlagStandPullNoWalk | kPlanFlagStandPullFightBack |
                                   kPlanFlagStandPullPathParam | kPlanFlagCrewGuard)) == 0);
    for (std::uint32_t timeout : {60u, 300u, 600u})
    {
        PlanStep pull = Step(0, 73, PlanStepKind::Pull, -70.5f, 463.0f, -4.4f);
        pull.entries = {11473};
        pull.flags = kPlanFlagStandPull | kPlanFlagStealthBait;
        pull.timeoutS = timeout;
        CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None);
        CHECK(!pull.timeoutDefaulted && (pull.flags & kPlanFlagStealthBait));
    }
    for (std::uint32_t badTimeout : {0u, 59u, 601u, 900u})
    {
        PlanStep bad = Step(0, 73, PlanStepKind::Pull, -70.5f, 463.0f, -4.4f);
        bad.entries = {11473};
        bad.flags = kPlanFlagStandPull | kPlanFlagStealthBait;
        bad.timeoutS = badTimeout;
        CHECK(NormalizePlanStep(bad) == PlanStepRefusal::BadParam);
    }
    PlanStep noStand = Step(0, 73, PlanStepKind::Pull, -70.5f, 463.0f, -4.4f);
    noStand.entries = {11473};
    noStand.flags = kPlanFlagStealthBait;
    noStand.timeoutS = 300;
    CHECK(NormalizePlanStep(noStand) == PlanStepRefusal::BadParam);
    PlanStep boss = Step(0, 74, PlanStepKind::Boss, -70.5f, 463.0f, -4.4f);
    boss.entry = 11473;
    boss.flags = kPlanFlagStandPull | kPlanFlagStealthBait;
    boss.timeoutS = 300;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 72, PlanStepKind::Move, -50.0f, 470.0f, -3.0f);
    move.flags = kPlanFlagStandPull | kPlanFlagStealthBait;
    move.timeoutS = 300;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
}

// fu: kPlanFlagStandPullFightBack (67108864): only a pull row that is also a stand pull; the flag alone, a move row and
// a boss row are refused.
static void TestStandPullFightBackFlag()
{
    CHECK(kPlanFlagStandPullFightBack == 67108864);
    PlanStep pull = Step(0, 40, PlanStepKind::Pull);
    pull.entries = {20134821};
    pull.flags = kPlanFlagStandPull | kPlanFlagStandPullFightBack;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None);
    pull.flags = kPlanFlagStandPull | kPlanFlagStandPullNoWalk | kPlanFlagStandPullFightBack;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None);
    pull.flags = kPlanFlagStandPullFightBack; // no stand pull
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 41, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagStandPullFightBack;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
    PlanStep boss = Step(0, 42, PlanStepKind::Boss);
    boss.entry = 7228;
    boss.flags = kPlanFlagStandPull | kPlanFlagStandPullFightBack;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::BadParam);
}

// ai::kPlanFlagNoSkip (262144): a boss row that must not be waived (its death gates a door or an event); any other
// kind is refused, and so is a row carrying both it and the old skip flag.
static void TestNoSkipFlagOnBossRowsOnly()
{
    CHECK(kPlanFlagNoSkip == 262144);
    CHECK((kPlanFlagNoSkip & (kPlanFlagProofCreature | kPlanFlagSkipUnreachable | kPlanFlagStandPull | kPlanFlagResetToGossip |
                              kPlanFlagDeadGossipOk | kPlanFlagEscortNpc | kPlanFlagExact | kPlanFlagNoDefer | kPlanFlagDoneData |
                              kPlanFlagDoneObject | kPlanFlagAmbush | kPlanFlagWadeOk)) == 0);
    PlanStep boss = Step(0, 250, PlanStepKind::Boss);
    boss.entry = 3653;
    boss.flags = kPlanFlagNoSkip;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::None && (boss.flags & kPlanFlagNoSkip));
    PlanStep wade = Step(0, 251, PlanStepKind::Boss);
    wade.entry = 3653;
    wade.flags = kPlanFlagNoSkip | kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(wade) == PlanStepRefusal::None && wade.flags == (kPlanFlagNoSkip | kPlanFlagWadeOk));
    PlanStep both = Step(0, 252, PlanStepKind::Boss);
    both.entry = 3653;
    both.flags = kPlanFlagNoSkip | kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(both) == PlanStepRefusal::BadParam);
    PlanStep pull = Step(0, 253, PlanStepKind::Pull);
    pull.entries = {3653};
    pull.flags = kPlanFlagNoSkip;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 254, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagNoSkip;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
}

// The loader marks a boss whose own leg reaches a door or object step before the leg's next fight step: his death opens
// it, so the default waiver must not pass it. A door after the next fight step, in another leg, or with no gate at all
// leaves the boss waivable; a legacy 4096 is upgraded (both flags on one row is refused).
static void TestGatedBossesAreNeverWaivedByDefault()
{
    auto sealedFlags = [](std::vector<PlanStep> steps) -> std::uint32_t {
        DungeonPlanTable table;
        CHECK(table.AddPlan("p", 1));
        for (PlanStep const& step : steps)
            CHECK(table.AddStep("p", step) == PlanStepRefusal::None);
        table.Seal();
        const DungeonPlan* plan = table.Find("p");
        return plan && !plan->steps.empty() ? plan->steps[0].flags : 0;
    };
    PlanStep boss = Step(0, 1, PlanStepKind::Boss, 1.0f, 2.0f, 3.0f);
    boss.entry = 3653;
    PlanStep move = Step(0, 2, PlanStepKind::Move, 4.0f, 5.0f, 6.0f);
    PlanStep open = Step(0, 3, PlanStepKind::Open, 7.0f, 8.0f, 9.0f);
    open.entry = 16400;
    PlanStep wait = Step(0, 4, PlanStepKind::WaitObject, 7.0f, 8.0f, 9.0f);
    wait.entry = 16400;
    wait.param = 1;
    // A door right behind the boss: the loader marks him, so a run that finds him away pauses instead of waiving.
    CHECK((sealedFlags({boss, move, open}) & kPlanFlagNoSkip));
    // A wait_object (and a use_on) is a gate too.
    PlanStep useOn = Step(0, 5, PlanStepKind::UseOn, 7.0f, 8.0f, 9.0f);
    useOn.entry = 141832;
    useOn.item = 9240;
    CHECK((sealedFlags({boss, wait}) & kPlanFlagNoSkip));
    CHECK((sealedFlags({boss, useOn}) & kPlanFlagNoSkip));
    // A pack between them: the door is that pack's business, not the boss's; nor is a door in another leg.
    PlanStep pull = Step(0, 2, PlanStepKind::Pull, 4.0f, 5.0f, 6.0f);
    pull.entries = {4851};
    PlanStep door = open;
    door.seq = 5;
    CHECK(!(sealedFlags({boss, pull, door}) & kPlanFlagNoSkip));
    PlanStep otherLegDoor = open;
    otherLegDoor.leg = 1;
    otherLegDoor.seq = 1;
    CHECK(!(sealedFlags({boss, move, otherLegDoor}) & kPlanFlagNoSkip));
    // A gate the route meets before the boss is not his.
    PlanStep doorBefore = open;
    doorBefore.seq = 0;
    PlanStep laterBoss = boss;
    laterBoss.seq = 1;
    CHECK(!(sealedFlags({doorBefore, laterBoss}) & kPlanFlagNoSkip));
    // A legacy 4096 on a gating boss is upgraded to 262144 (a skipped door boss would block the route).
    boss.flags = kPlanFlagSkipUnreachable;
    std::uint32_t const legacy = sealedFlags({boss, move, open});
    CHECK((legacy & kPlanFlagNoSkip) && !(legacy & kPlanFlagSkipUnreachable));
    // No gate at all: waivable by default, as the issue wants for a roaming boss.
    boss.flags = 0;
    CHECK(!(sealedFlags({boss, move}) & kPlanFlagNoSkip));
}

// The loader's required-boss list marks a boss by plan and entry, so a plan re-export that moves or renumbers his
// row cannot drop the never-skip flag (a fresh row has no flag at all). A wrong plan, entry or a sealed table marks
// nothing.
static void TestRequiredBossEntryIsNeverWaived()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("p", 1));
    PlanStep boss = Step(7, 99, PlanStepKind::Boss, 1.0f, 2.0f, 3.0f);
    boss.entry = 3654;
    CHECK(table.AddStep("p", boss) == PlanStepRefusal::None);
    PlanStep other = Step(0, 1, PlanStepKind::Boss, 4.0f, 5.0f, 6.0f);
    other.entry = 3653;
    CHECK(table.AddStep("p", other) == PlanStepRefusal::None);
    CHECK(!table.MarkBossEntryNoSkip("p", 0));
    CHECK(!table.MarkBossEntryNoSkip("missing", 3654));
    CHECK(!table.MarkBossEntryNoSkip("p", 9999));
    CHECK(table.MarkBossEntryNoSkip("p", 3654));
    // The other boss of the plan is untouched.
    table.Seal();
    const DungeonPlan* plan = table.Find("p");
    CHECK(plan && plan->steps.size() == 2);
    CHECK(plan->steps[0].entry == 3653 && !(plan->steps[0].flags & kPlanFlagNoSkip)); // (leg 0 sorts first)
    CHECK(plan->steps[1].entry == 3654 && (plan->steps[1].flags & kPlanFlagNoSkip));
    CHECK(!table.MarkBossEntryNoSkip("p", 3654)); // sealed
}

// ai::kPlanFlagSwimOk (524288): a move, pull or boss row may end in deep water; any other kind is refused. Plan data only.
static void TestSwimFlagOnRowKinds()
{
    CHECK(kPlanFlagSwimOk == 524288);
    CHECK((kPlanFlagSwimOk & (kPlanFlagWadeOk | kPlanFlagNoSkip | kPlanFlagEscortNpc | kPlanFlagExact | kPlanFlagStandPull)) == 0);
    PlanStep move = Step(0, 250, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagSwimOk;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::None && (move.flags & kPlanFlagSwimOk));
    PlanStep pull = Step(0, 251, PlanStepKind::Pull);
    pull.entries = {5053};
    pull.flags = kPlanFlagSwimOk;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None && (pull.flags & kPlanFlagSwimOk));
    PlanStep boss = Step(0, 252, PlanStepKind::Boss);
    boss.entry = 3654;
    boss.flags = kPlanFlagSwimOk;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::None && (boss.flags & kPlanFlagSwimOk));
    PlanStep hold = Step(0, 253, PlanStepKind::Hold);
    hold.entries = {3636};
    hold.flags = kPlanFlagSwimOk;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::BadParam);
    PlanStep gossip = Step(0, 254, PlanStepKind::Gossip, 1.0f, 2.0f, 3.0f);
    gossip.entry = 3678;
    gossip.param = 1;
    gossip.flags = kPlanFlagSwimOk;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
    PlanStep direct = Step(0, 255, PlanStepKind::MoveDirect, 1.0f, 2.0f, 3.0f);
    direct.flags = kPlanFlagSwimOk;
    CHECK(NormalizePlanStep(direct) == PlanStepRefusal::BadParam);
}


static void TestWadeFlagOnRowHopsOnly()
{
    CHECK(kPlanFlagWadeOk == 131072);
    CHECK((kPlanFlagWadeOk & (kPlanFlagProofCreature | kPlanFlagSkipUnreachable | kPlanFlagStandPull | kPlanFlagResetToGossip |
                              kPlanFlagDeadGossipOk | kPlanFlagEscortNpc | kPlanFlagExact | kPlanFlagNoDefer | kPlanFlagDoneData |
                              kPlanFlagDoneObject | kPlanFlagAmbush)) == 0);
    PlanStep move = Step(0, 240, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::None && (move.flags & kPlanFlagWadeOk));
    PlanStep pull = Step(0, 241, PlanStepKind::Pull);
    pull.entries = {5053};
    pull.flags = kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None && (pull.flags & kPlanFlagWadeOk));
    PlanStep boss = Step(0, 242, PlanStepKind::Boss);
    boss.entry = 3654;
    boss.flags = kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::None && (boss.flags & kPlanFlagWadeOk));
    PlanStep hold = Step(0, 243, PlanStepKind::Hold);
    hold.entries = {3636};
    hold.flags = kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::BadParam);
    PlanStep gossip = Step(0, 244, PlanStepKind::Gossip, 1.0f, 2.0f, 3.0f);
    gossip.entry = 3678;
    gossip.param = 1;
    gossip.flags = kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
    // The exact flag's own row (a move_direct) has no wade: the hop is a straight line the probe did not check.
    PlanStep direct = Step(0, 245, PlanStepKind::MoveDirect, 1.0f, 2.0f, 3.0f);
    direct.flags = kPlanFlagWadeOk;
    CHECK(NormalizePlanStep(direct) == PlanStepRefusal::BadParam);
    // A wade move keeps its other bits.
    PlanStep both = Step(0, 246, PlanStepKind::Boss);
    both.entry = 3653;
    both.flags = kPlanFlagWadeOk | kPlanFlagSkipUnreachable;
    CHECK(NormalizePlanStep(both) == PlanStepRefusal::None && both.flags == (kPlanFlagWadeOk | kPlanFlagSkipUnreachable));
}

static void TestResetToGossipFlagOnlyOnUnitsHold()
{
    CHECK(kPlanFlagResetToGossip == 16384);
    PlanStep hold = Step(0, 33, PlanStepKind::Hold);
    hold.entries = {62498, 62496, 62497, 62499};
    hold.flags = kPlanFlagResetToGossip;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::None && (hold.flags & kPlanFlagResetToGossip));
    // A hold done by data or by an object has its own reset rule: refused.
    PlanStep data = hold;
    data.entry = 1;
    data.param = 3;
    data.flags = kPlanFlagResetToGossip | kPlanFlagDoneData;
    CHECK(NormalizePlanStep(data) == PlanStepRefusal::BadParam);
    PlanStep object = hold;
    object.entry = 124369;
    object.param = 1;
    object.flags = kPlanFlagResetToGossip | kPlanFlagDoneObject;
    CHECK(NormalizePlanStep(object) == PlanStepRefusal::BadParam);
    // Any other kind is refused, not ignored.
    PlanStep gossip = Step(0, 34, PlanStepKind::Gossip);
    gossip.entry = 62498;
    gossip.param = 1;
    gossip.flags = kPlanFlagResetToGossip;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 35, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagResetToGossip;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
}

// A hold row may run to kPlanMaxHoldTimeoutS (AQ20 Rajaxx's seven waves, about 1500 s); every other kind stops at 600.
static void TestHoldTimeoutCeiling()
{
    CHECK(kPlanMaxHoldTimeoutS == 1800 && kPlanMaxTimeoutS == 600);
    PlanStep hold = Step(0, 40, PlanStepKind::Hold);
    hold.entries = {15341};
    hold.timeoutS = 1500;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::None && hold.timeoutS == 1500);
    hold.timeoutS = 1800;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::None);
    hold.timeoutS = 1801;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::BadTimeout);
    PlanStep wait = Step(0, 41, PlanStepKind::WaitObject);
    wait.entry = 124372;
    wait.param = 1;
    wait.timeoutS = 601;
    CHECK(NormalizePlanStep(wait) == PlanStepRefusal::BadTimeout);
    PlanStep boss = Step(0, 42, PlanStepKind::Boss);
    boss.entry = 7228;
    boss.timeoutS = 601;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::BadTimeout);
}

static void TestDeadGossipFlagOnlyOnUnitsHold()
{
    // #243 round 1: a units hold whose starting NPC may already be dead (Zul'Farrak's Bly). The run leader only knows the NPC
    // was dead from the gossip row it counted done, so the flag is read on a units hold alone.
    CHECK(kPlanFlagDeadGossipOk == 32768);
    CHECK((kPlanFlagDeadGossipOk & kPlanFlagResetToGossip) == 0);
    PlanStep hold = Step(0, 33, PlanStepKind::Hold);
    hold.entries = {7604, 7608, 7606, 7605};
    hold.flags = kPlanFlagDeadGossipOk;
    CHECK(NormalizePlanStep(hold) == PlanStepRefusal::None && (hold.flags & kPlanFlagDeadGossipOk));
    // A hold done by data or by an object ends by that data: refused.
    PlanStep data = hold;
    data.entry = 1;
    data.param = 3;
    data.flags = kPlanFlagDeadGossipOk | kPlanFlagDoneData;
    CHECK(NormalizePlanStep(data) == PlanStepRefusal::BadParam);
    PlanStep object = hold;
    object.entry = 124369;
    object.param = 1;
    object.flags = kPlanFlagDeadGossipOk | kPlanFlagDoneObject;
    CHECK(NormalizePlanStep(object) == PlanStepRefusal::BadParam);
    // Never together with reset_to_gossip: a starting NPC already dead starts no event to reset.
    PlanStep both = hold;
    both.flags = kPlanFlagDeadGossipOk | kPlanFlagResetToGossip;
    CHECK(NormalizePlanStep(both) == PlanStepRefusal::BadParam);
    // Any other kind is refused, not ignored.
    PlanStep gossip = Step(0, 34, PlanStepKind::Gossip);
    gossip.entry = 7604;
    gossip.param = 1;
    gossip.flags = kPlanFlagDeadGossipOk;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 35, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagDeadGossipOk;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
}

static void TestPlainOpenUnchanged()
{
    // A plain open with a radius, extra entries and no param still loads: none
    // of the proof rules touches it.
    PlanStep open = Step(0, 205, PlanStepKind::Open, 1858.7f, 1053.8f, 8.9f);
    open.entry = 128403;
    open.radius = 12.0f;
    open.entries = {5};
    CHECK(NormalizePlanStep(open) == PlanStepRefusal::None);
}

// Spec item-leg-skip B1/F13: ai_dungeon_leg_need rows through DungeonPlanTable::AddLegNeed.
static void TestLegNeedRowsRefused()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("bfd", 48));
    PlanStep step = Step(1, 1, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    CHECK(table.AddStep("bfd", step) == PlanStepRefusal::None);

    PlanLegNeed need;
    need.item = 0; // MissingItem
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::MissingItem);
    need.leg = 1;
    need.item = 11000;
    need.mode = LegNeedMode::None; // BadMode 0
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::BadMode);
    need.mode = static_cast<LegNeedMode>(4); // BadMode 4
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::BadMode);
    need.mode = LegNeedMode::Optional;
    need.pick = 50; // BadPick: pick on a non-door mode
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::BadPick);
    need.pick = 301; // BadPick over 300 even on a door
    need.mode = LegNeedMode::Door;
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::BadPick);
    need.pick = 0;
    need.object = 170560; // BadObject: object on a non-door mode
    need.mode = LegNeedMode::Optional;
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::BadObject);
    need.mode = LegNeedMode::Door;
    need.object = 0; // a door row needs its object
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::BadObject);
    PlanLegNeed unknown = need;
    unknown.leg = 1;
    unknown.object = 170560;
    CHECK(table.AddLegNeed("nope", unknown) == PlanNeedRefusal::UnknownPlan);
    need.leg = 7; // NoSuchLeg: no step with that leg
    need.object = 170560;
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::NoSuchLeg);
    need.leg = 1;
    need.object = 170560;
    need.name = "Shadowforge Key";
    need.how = "Dark Iron Legacy quest (Searing Gorge/BRD)";
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::None);
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::Duplicate);
    table.Seal();
    CHECK(table.AddLegNeed("bfd", need) == PlanNeedRefusal::Sealed);
    const DungeonPlan* plan = table.Find("bfd");
    CHECK(plan != nullptr);
    std::vector<const PlanLegNeed*> ofLeg = plan->NeedsOfLeg(1);
    CHECK(ofLeg.size() == 1 && ofLeg[0]->item == 11000 && ofLeg[0]->object == 170560);
    CHECK(std::string(PlanNeedRefusalName(PlanNeedRefusal::BadObject)) == "BadObject");
    CHECK(plan->NeedsOfLeg(2).empty());
}

// NeedsOfLeg returns the leg's needs sorted by (leg, item).
static void TestNeedsOfLegSorted()
{
    DungeonPlanTable table;
    CHECK(table.AddPlan("bfd", 48));
    CHECK(table.AddStep("bfd", Step(1, 1, PlanStepKind::Move, 1.0f, 2.0f, 3.0f)) == PlanStepRefusal::None);
    PlanLegNeed second;
    second.leg = 1;
    second.item = 12000;
    second.mode = LegNeedMode::Optional;
    CHECK(table.AddLegNeed("bfd", second) == PlanNeedRefusal::None);
    PlanLegNeed first;
    first.leg = 1;
    first.item = 11000;
    first.mode = LegNeedMode::Door;
    first.pick = 250;
    first.object = 170560;
    first.name = "Shadowforge Key";
    first.how = "Dark Iron Legacy quest (Searing Gorge/BRD)";
    CHECK(table.AddLegNeed("bfd", first) == PlanNeedRefusal::None);
    table.Seal();
    const DungeonPlan* plan = table.Find("bfd");
    CHECK(plan != nullptr);
    std::vector<const PlanLegNeed*> ofLeg = plan->NeedsOfLeg(1);
    CHECK(ofLeg.size() == 2);
    CHECK(ofLeg[0]->item == 11000 && ofLeg[1]->item == 12000);
}

// A pull row's `item` is the bodies ceiling of the aggro estimate (max_bodies); over
// kPlanMaxPullBodies the row is refused. A move row's item is not read by this rule.
static void TestPullRowItemIsTheBodiesCeiling()
{
    CHECK(kPlanMaxPullBodies == 80);
    PlanStep pull = Step(0, 1, PlanStepKind::Pull);
    pull.entries = {51590};
    pull.item = 27;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None);
    pull.item = 80;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::None);
    pull.item = 81;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 2, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.item = 81;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::None);
    move.item = 14000;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::None);
}

// rest_full (1048576, kPlanFlagRestFull): a `rest` row rests to 95 % health and mana (DungeonRunPolicy.h
// kFullRestLines) instead of the ordinary end lines; on any other kind it is refused, and a rest row takes no other flag.
static void TestRestFullFlag()
{
    CHECK(kPlanFlagRestFull == 1048576);
    PlanStep rest = Step(0, 40, PlanStepKind::Rest, -690.0f, 526.0f, -276.4f);
    rest.flags = kPlanFlagRestFull;
    CHECK(NormalizePlanStep(rest) == PlanStepRefusal::None && (rest.flags & kPlanFlagRestFull));
    rest.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(rest) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 41, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagRestFull;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
    PlanStep pull = Step(0, 42, PlanStepKind::Pull);
    pull.entries = {7286};
    pull.flags = kPlanFlagRestFull;
    CHECK(NormalizePlanStep(pull) == PlanStepRefusal::BadParam);
}

// wait_for_npc (4194304, kPlanFlagWaitForNpc, #1008): a gossip row sends its order again while the NPC is not there yet; any other
// kind refuses it, and a gossip row may carry it next to the dead-is-done flag.
static void TestWaitForNpcFlag()
{
    CHECK(kPlanFlagWaitForNpc == 4194304);
    PlanStep gossip = Step(0, 50, PlanStepKind::Gossip, 1877.5f, 1199.6f, 8.9f);
    gossip.entry = 7607;
    gossip.param = 1;
    gossip.flags = kPlanFlagWaitForNpc;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::None && (gossip.flags & kPlanFlagWaitForNpc));
    gossip.flags = kPlanFlagWaitForNpc | kPlanFlagDeadNpcIsDone;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::None);
    gossip.flags = kPlanFlagWaitForNpc | kPlanFlagSkipUnreachable; // the wait pauses before a door row's skip could end the step
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
    gossip.flags = kPlanFlagWaitForNpc | kPlanFlagNoDefer;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
    PlanStep move = Step(0, 51, PlanStepKind::Move, 1.0f, 2.0f, 3.0f);
    move.flags = kPlanFlagWaitForNpc;
    CHECK(NormalizePlanStep(move) == PlanStepRefusal::BadParam);
    PlanStep boss = Step(0, 52, PlanStepKind::Boss, 1.0f, 2.0f, 3.0f);
    boss.entry = 7795;
    boss.flags = kPlanFlagWaitForNpc;
    CHECK(NormalizePlanStep(boss) == PlanStepRefusal::BadParam);
}

// quest_only_ok (8388608, kPlanFlagQuestOnlyOk, #1008): a loot row with no item the plan attests as holding quest items only; refused on
// a loot row with an item and on every other kind.
static void TestQuestOnlyOkFlag()
{
    CHECK(kPlanFlagQuestOnlyOk == 8388608);
    PlanStep loot = Step(0, 60, PlanStepKind::Loot, 1.0f, 2.0f, 3.0f);
    loot.entry = 128403;
    loot.flags = kPlanFlagQuestOnlyOk | kPlanFlagGoneIsDone;
    CHECK(NormalizePlanStep(loot) == PlanStepRefusal::None && (loot.flags & kPlanFlagQuestOnlyOk));
    loot.item = 5000;
    CHECK(NormalizePlanStep(loot) == PlanStepRefusal::BadParam);
    PlanStep open = Step(0, 61, PlanStepKind::Open, 1.0f, 2.0f, 3.0f);
    open.entry = 3705;
    open.flags = kPlanFlagQuestOnlyOk;
    CHECK(NormalizePlanStep(open) == PlanStepRefusal::BadParam);
    PlanStep gossip = Step(0, 62, PlanStepKind::Gossip, 1.0f, 2.0f, 3.0f);
    gossip.entry = 7607;
    gossip.param = 1;
    gossip.flags = kPlanFlagQuestOnlyOk;
    CHECK(NormalizePlanStep(gossip) == PlanStepRefusal::BadParam);
}

static void TestQuestRow()
{
    PlanStep q = Step(7, 27, PlanStepKind::Quest, 891.2f, -197.9f, -43.6f);
    q.entry = 9503;       // Private Rocknot
    q.item = 4295;        // Rocknot's Ale
    q.param = 3;          // three turn-ins open the bar door
    q.door = 170571;
    q.objectState = 1;    // active: the bar door stands open
    q.timeoutS = 180;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::None && q.param == 3 && q.door == 170571);
    // The team flags are read like the other door rows; any other flag is refused, not ignored.
    q.flags = kPlanFlagAlliance;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::None);
    for (std::uint32_t flag : {kPlanFlagDeadNpcIsDone, kPlanFlagSkipUnreachable, kPlanFlagWaitForNpc, kPlanFlagGoneIsDone})
    {
        q.flags = flag;
        CHECK(NormalizePlanStep(q) == PlanStepRefusal::BadParam);
    }
    q.flags = 0;
    // The vendor's three columns stand together, and the count is what one turn-in needs.
    q.vendor = 9499;
    q.vendorItem = 11325;
    q.vendorCount = 6;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::None);
    q.vendorCount = 0;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::BadParam);
    q.vendorItem = 0;
    q.vendor = 0;
    q.vendorCount = 2;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::BadParam);
    q.vendorCount = 0;
    // The object state needs the door, is 0-2, and the wait is capped by the row's timeout only.
    q.objectState = 0;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::None);
    q.door = 0;
    q.objectState = 1;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::BadParam);
    q.door = 170571;
    q.objectState = 3;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::BadParam);
    q.objectState = 1;
    q.timeoutS = 601;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::BadTimeout);
    q.timeoutS = 0;
    CHECK(NormalizePlanStep(q) == PlanStepRefusal::None && q.timeoutS == kPlanDefaultTimeoutS && q.timeoutDefaulted);
    // The NPC, the quest id and the repeat count are required; a repeat is 1-10.
    PlanStep bare = q;
    bare.param = 1;
    CHECK(NormalizePlanStep(bare) == PlanStepRefusal::None);
    bare.param = 0;
    CHECK(NormalizePlanStep(bare) == PlanStepRefusal::BadParam);
    bare.param = kPlanMaxQuestRepeat + 1;
    CHECK(NormalizePlanStep(bare) == PlanStepRefusal::BadParam);
    bare.param = 1;
    bare.item = 0;
    CHECK(NormalizePlanStep(bare) == PlanStepRefusal::MissingEntry);
    bare.item = 4295;
    bare.entry = 0;
    CHECK(NormalizePlanStep(bare) == PlanStepRefusal::MissingEntry);
    // Its columns are refused on every other kind.
    PlanStep other = Step(7, 28, PlanStepKind::Gossip, 891.2f, -197.9f, -43.6f);
    other.entry = 9503;
    other.param = 1;
    other.vendor = 9499;
    CHECK(NormalizePlanStep(other) == PlanStepRefusal::BadParam);
    other.vendor = 0;
    other.objectState = 1;
    CHECK(NormalizePlanStep(other) == PlanStepRefusal::BadParam);
}

int main()
{
    TestPullRowItemIsTheBodiesCeiling();
    TestQuestOnlyOkFlag();
    TestWaitForNpcFlag();
    TestDoorRowsAndTeamFlags();
    TestLegNeedRowsRefused();
    TestNeedsOfLegSorted();
    TestOpenProofRowParses();
    TestOpenProofIsNoPlainKind();
    TestOpenProofNormalize();
    TestProofCreatureFlagOnlyOnOpenProof();
    TestPlainOpenUnchanged();
    TestStandPullFlagOnBossAndPull();
    TestStandPullFightBackFlag();
    TestStealthBaitFlag();
    TestNoSkipFlagOnBossRowsOnly();
    TestGatedBossesAreNeverWaivedByDefault();
    TestRequiredBossEntryIsNeverWaived();
    TestWadeFlagOnRowHopsOnly();
    TestSwimFlagOnRowKinds();
    TestResetToGossipFlagOnlyOnUnitsHold();
    TestDeadGossipFlagOnlyOnUnitsHold();
    TestHoldTimeoutCeiling();
    TestBossStepsJoinTheirTacticSubjects();
    TestPlanUnits();
    TestPlanUnitsRanks();
    TestPlanListsFailOnTheirOwn();
    TestInterruptSpells();
    TestKinds();
    TestQuestRow();
    TestEntries();
    TestNormalize();
    TestRestFullFlag();
    TestTable();
    TestStepLabel();
    TestBossEntries();
    TestBossRows();
    TestLaterOwner();
    TestOtherOwner();
    TestLongHops();
    std::cout << "test_dungeon_plan_policy: ok\n";
    return 0;
}
