// Standalone test of the PURE half of the run's object, loot and use tasks (forever/src/host/run/TbRunTasksPure.h; package O9, forever/docs/SLICE9-DOORS-NOTES.md):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_run_tasks.cpp -o /tmp/test_run_tasks && /tmp/test_run_tasks
// It runs next to the run leader's own header (runtime/DungeonRunPolicy.h) so that every answer text is checked against the policy's parsers.
#include "forever/src/host/run/TbRunOrdersPure.h"
#include "forever/src/host/run/TbRunTasksPure.h"
#include "forever/src/host/run/TbItemPointProof.h"
#include "runtime/DungeonRunPolicy.h"
#include "forever/src/host/run/TbRunRitualPure.h"

#include <cstdio>

namespace od = TortoiseBots::run::orders;
namespace tk = TortoiseBots::run::tasks;
namespace DR = TortoiseBots::DungeonRun;
namespace RC = TortoiseBots::RemoteCommander;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static od::Parsed Parse(std::string const& order, bool expect = true)
{
    od::Parsed p;
    std::string code, message;
    bool const ok = od::ParseOrder(order, p, code, message);
    if (ok != expect)
        std::printf("  parse of '%s': ok=%d code=%s msg=%s\n", order.c_str(), ok, code.c_str(), message.c_str());
    CHECK(ok == expect);
    return p;
}

// The strings the policy builds for the task steps (DungeonRunPolicy.h TaskStep: "open " + EntryArg + " " + carrier; LootOrderText: "loot " + target + " " + bot + item;
// "lootmethod ffa"; the restore "lootmethod " + name; "use " + entry + " " + carrier).
static void TestGrammar()
{
    od::Parsed p = Parse("open " + DR::EntryArg(17153, -290.3f, -537.0f, 24.7f) + " Mtank");
    CHECK(p.verb == od::Verb::Open && p.task.verb == tk::Verb::Open && p.task.bot == "Mtank");
    CHECK(p.task.spec.ByEntry() && p.task.spec.entry == 17153 && p.task.spec.hasPoint && std::fabs(p.task.spec.point.x + 290.3f) < 0.06f);
    p = Parse("open " + DR::EntryArg(16398, -102.0f, -705.0f, 7.7f) + " Mtank");
    CHECK(p.task.spec.entry == 16398);
    // a boss corpse by its handle (ReadFacts' bossCorpseGuid), with and without the item
    p = Parse("loot " + DR::GuidArg(12) + " Mtank");
    CHECK(p.verb == od::Verb::Loot && !p.task.spec.ByEntry() && p.task.spec.guid == 12 && p.task.itemId == 0);
    p = Parse("loot " + DR::GuidArg(12) + " Mtank 5397");
    CHECK(p.task.itemId == 5397 && p.task.bot == "Mtank");
    p = Parse("loot " + DR::EntryArg(17155, -96.0f, -722.0f, 18.0f) + " Mtank 5397");
    CHECK(p.task.spec.entry == 17155 && p.task.itemId == 5397);
    // The plan-point retry after the row's own corpse answered gone or empty (DungeonRunPolicy.h LootOrderText): the order
    // leaves that body out of the task half's corpse search, with and without the item, and carries every handle named.
    p = Parse("loot " + DR::EntryArg(17155, -96.0f, -722.0f, 18.0f) + " Mtank 5397 skip:" + DR::GuidArg(3));
    CHECK(p.task.spec.entry == 17155 && p.task.spec.hasPoint && p.task.itemId == 5397 && p.task.skip.size() == 1 && p.task.skip[0] == 3);
    p = Parse("loot " + DR::EntryArg(17155, -96.0f, -722.0f, 18.0f) + " Mtank skip:" + DR::GuidArg(3) + "+" + DR::GuidArg(4));
    CHECK(p.task.itemId == 0 && p.task.skip.size() == 2 && p.task.skip[0] == 3 && p.task.skip[1] == 4);
    p = Parse("loot " + DR::GuidArg(12) + " Mtank skip:" + DR::GuidArg(3));
    CHECK(!p.task.spec.ByEntry() && p.task.skip.size() == 1 && p.task.skip[0] == 3);
    // the free-for-all detour and its restore (the policy builds them from RemoteCommander::LootMethodName)
    p = Parse("lootmethod ffa");
    CHECK(p.verb == od::Verb::LootMethod && p.task.method == RC::kLootFfa && !p.task.hasThreshold);
    for (int m : { RC::kLootFfa, RC::kLootRoundRobin, RC::kLootMaster, RC::kLootGroup, RC::kLootNeedBeforeGreed })
    {
        p = Parse(std::string("lootmethod ") + RC::LootMethodName(m));
        CHECK(p.task.method == m);
    }
    p = Parse("lootmethod group rare");
    CHECK(p.task.hasThreshold && p.task.threshold == 3);
    p = Parse("use 5397 Mtank");
    CHECK(p.verb == od::Verb::Use && p.task.itemId == 5397 && p.task.bot == "Mtank");
    // broken ones are `invalid`, never accepted
    for (char const* bad : { "loot", "loot 12", "loot entry:0 Mtank", "loot 12 Mtank x", "open", "open 12", "open entry:1@1,2 Mtank", "lootmethod", "lootmethod sideways", "lootmethod group 9 9", "use 5397", "use abc Mtank",
             "loot entry:1@1,2,3 Mtank skip:", "loot entry:1@1,2,3 Mtank skip:0xzz", "loot entry:1@1,2,3 Mtank 5397 5398",
             "loot entry:1@1,2,3 Mtank skip:0x1 skip:0x2", "loot entry:1@1,2,3 Mtank 5397 5398 5399",
             "loot entry:1@1,2,3 Mtank skip:0x1,0x2", "loot entry:1@1,2,3 Mtank skip:0x1+" })
    {
        od::Parsed q;
        std::string code, message;
        CHECK(!od::ParseOrder(bad, q, code, message));
        CHECK(code == "invalid");
    }
}

static void TestMethod()
{
    auto order = [](char const* text) { return Parse(text).task; };
    CHECK(tk::JudgeLootMethod(order("lootmethod ffa")).ok);
    CHECK(tk::JudgeLootMethod(order("lootmethod group")).ok);
    CHECK(tk::JudgeLootMethod(order("lootmethod rr")).ok);
    CHECK(tk::JudgeLootMethod(order("lootmethod group epic")).ok);
    CHECK(tk::JudgeLootMethod(order("lootmethod master")).ok);
    CHECK(tk::JudgeLootMethod(order("lootmethod nbg")).ok);
    CHECK(tk::ChooseLootMaster(RC::kLootMaster, true) == tk::LootMasterTarget::BoundMaster);
    CHECK(tk::ChooseLootMaster(RC::kLootMaster, false) == tk::LootMasterTarget::GroupLeader);
    for (int m : { RC::kLootFfa, RC::kLootRoundRobin, RC::kLootGroup, RC::kLootNeedBeforeGreed })
    {
        CHECK(tk::ChooseLootMaster(m, true) == tk::LootMasterTarget::Empty);
        CHECK(tk::ChooseLootMaster(m, false) == tk::LootMasterTarget::Empty);
    }
    // The packet goes through a session whose own character leads the group (the core's handler refuses any other): the
    // caller in a player-led party, the lead bot in a bot-led one, no actor when someone else leads.
    // case: lootmethod_actor_follows_the_group_leader
    CHECK(tk::LootMethodActorFor(true, false) == tk::LootMethodActor::Caller);
    CHECK(tk::LootMethodActorFor(false, true) == tk::LootMethodActor::Lead);
    CHECK(tk::LootMethodActorFor(true, true) == tk::LootMethodActor::Caller);
    CHECK(tk::LootMethodActorFor(false, false) == tk::LootMethodActor::None);
    tk::MethodVerdict v = tk::JudgeLootMethod(order("lootmethod group common"));      // the core refuses a threshold below uncommon
    CHECK(!v.ok && v.code == "invalid");
    // the core's methods as the policy reads them: PERSONAL_LOOT (5) and anything unknown are "no method"
    CHECK(tk::PolicyLootMethod(0) == RC::kLootFfa && tk::PolicyLootMethod(1) == RC::kLootRoundRobin && tk::PolicyLootMethod(2) == RC::kLootMaster);
    CHECK(tk::PolicyLootMethod(3) == RC::kLootGroup && tk::PolicyLootMethod(4) == RC::kLootNeedBeforeGreed);
    CHECK(tk::PolicyLootMethod(5) == -1 && tk::PolicyLootMethod(6) == -1 && tk::PolicyLootMethod(200) == -1);
    // The detour's saved method is restored only while the same group still runs free-for-all: a group change
    // or a method a player chose since is never overwritten.
    CHECK(tk::LootRestoreStillFfa(0));
    CHECK(!tk::LootRestoreStillFfa(1) && !tk::LootRestoreStillFfa(2) && !tk::LootRestoreStillFfa(3) &&
        !tk::LootRestoreStillFfa(4) && !tk::LootRestoreStillFfa(5) && !tk::LootRestoreStillFfa(200));
    CHECK(tk::JudgeLootRestore(101, 101, 0) == tk::LootRestoreCheck::Restore);
    CHECK(tk::JudgeLootRestore(101, 0, 0) == tk::LootRestoreCheck::WaitNoGroup);
    CHECK(tk::JudgeLootRestore(101, 202, 0) == tk::LootRestoreCheck::ClearDrop);
    CHECK(tk::JudgeLootRestore(0, 202, 0) == tk::LootRestoreCheck::ClearDrop);
    CHECK(tk::JudgeLootRestore(101, 101, 3) == tk::LootRestoreCheck::ClearDrop);
    CHECK(tk::LootRestoreLogDue(1000, 0));
    CHECK(!tk::LootRestoreLogDue(1000 + tk::kLootRestoreRefusedLogMs - 1, 1000));
    CHECK(tk::LootRestoreLogDue(1000 + tk::kLootRestoreRefusedLogMs, 1000));
    std::string why;
    CHECK(tk::RunLootMethodOk(RC::kLootGroup, why));
    CHECK(tk::RunLootMethodOk(RC::kLootNeedBeforeGreed, why));
    CHECK(!tk::RunLootMethodOk(RC::kLootFfa, why) && why.find("ffa") != std::string::npos);
    CHECK(!tk::RunLootMethodOk(-1, why) && why.find("personal") != std::string::npos);
    // a method changed under a running run is refused by the same rule: the run pauses and its pending task dies before any act
    CHECK(!tk::RunLootMethodOk(RC::kLootRoundRobin, why) && why.find("rr") != std::string::npos);
    CHECK(!tk::RunLootMethodOk(RC::kLootMaster, why) && why.find("master") != std::string::npos);
    CHECK(tk::StartBagsOk(12) && tk::StartBagsOk(16) && !tk::StartBagsOk(11) && !tk::StartBagsOk(0));
    CHECK(DR::kTaskCapMs > tk::kTaskCapMs);
}

static void TestStartBags()
{
    // A ready party: nothing to clean, nothing to refuse.
    tk::StartBagsPlan plan = tk::PlanStartBags({ { 12, 0 }, { 20, 0 } });
    CHECK(!plan.refuse && plan.clean == std::vector<uint32_t>({ 0, 0 }));

    // One member short: it loses exactly its shortfall, and only it.
    plan = tk::PlanStartBags({ { 5, 9 }, { 16, 0 } });
    CHECK(!plan.refuse && plan.clean == std::vector<uint32_t>({ 7, 0 }));

    // The junk must cover the whole shortfall: one slot short refuses and destroys nothing.
    plan = tk::PlanStartBags({ { 5, 9 }, { 4, 7 } });
    CHECK(plan.refuse && plan.refuseAt == 1 && plan.clean == std::vector<uint32_t>({ 0, 0 }));

    // All or nothing: a member that could clean keeps its junk when another member refuses.
    plan = tk::PlanStartBags({ { 0, 12 }, { 11, 0 } });
    CHECK(plan.refuse && plan.refuseAt == 1 && plan.clean == std::vector<uint32_t>({ 0, 0 }));

    // Exactly enough junk, and a shortfall at the floor boundary.
    plan = tk::PlanStartBags({ { 0, 12 }, { 11, 1 } });
    CHECK(!plan.refuse && plan.clean == std::vector<uint32_t>({ 12, 1 }));
    plan = tk::PlanStartBags({});
    CHECK(!plan.refuse && plan.clean.empty());
}

static void TestLock()
{
    RC::LockFacts f;
    CHECK(tk::JudgeLock(f).ok);                                     // no lock rows: open
    f.keyItem = 5397;                                               // the cannon's lock 83: key item 5397
    tk::LockJudgement j = tk::JudgeLock(f);
    CHECK(!j.ok && j.code == "no-item");
    f.hasKey = true;
    CHECK(tk::JudgeLock(f).ok);
    RC::LockFacts skill;
    skill.skillId = 633;
    skill.reqSkill = 25;
    skill.skillValue = 1;
    j = tk::JudgeLock(skill);
    CHECK(!j.ok && j.code == "locked");
    skill.skillValue = 25;
    CHECK(tk::JudgeLock(skill).ok);
    // a door is used once: an open one (state != ready) is never used again (the core's Use toggles a door)
    CHECK(!tk::AlreadyUsed(1) && tk::AlreadyUsed(0) && tk::AlreadyUsed(2));
}

static tk::Obs Walking(float distance)
{
    tk::Obs o;
    o.distance = distance;
    o.inRange = false;
    return o;
}

// Runs the clock `looks` times at 250 ms; returns the first step that is not a wait or a walk order.
static tk::Step Run(tk::TaskRec& r, tk::Obs const& o, int looks = 1)
{
    tk::Step s;
    for (int i = 0; i < looks; ++i)
    {
        s = tk::Advance(r, o, RC::kTaskTickMs);
        if (s.what != tk::Do::Wait && s.what != tk::Do::OrderWalk)
            return s;
    }
    return s;
}

static void TestDoor()
{
    // walk, act, effect: Deadmines leg 4's Heavy Door
    tk::TaskRec r = tk::MakeRec(tk::Kind::Open, false, false, 0, 9.0f);
    tk::Obs o = Walking(9.0f);
    tk::Step s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::OrderWalk);                             // the first look sends the bot to its stand
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Wait);                                  // ... and waits
    o.moving = true;
    for (int i = 0; i < 20; ++i)
        CHECK(tk::Advance(r, o, RC::kTaskTickMs).what == tk::Do::Wait);   // a walking bot is not sent again
    o.moving = false;
    o.distance = 4.0f;
    o.inRange = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct && r.state.stage == RC::TaskStage::Act);
    r.baseline = tk::PackState(0, 1);
    tk::NoteActStart(r, true, false, "", "");
    o.objectState = tk::PackState(0, 1);
    CHECK(tk::Advance(r, o, RC::kTaskTickMs).what == tk::Do::Wait);   // no reaction yet
    o.objectState = tk::PackState(1, 0);                              // the door changed state (activated, open)
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Succeed && s.message == "opened");
}

static void TestDoorFailures()
{
    // a fight on the way: in-combat (the policy sends the order again: TaskResendable)
    tk::TaskRec r = tk::MakeRec(tk::Kind::Open, false, false, 0, 9.0f);
    tk::Obs o = Walking(9.0f);
    o.inCombat = true;
    tk::Step s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "in-combat");
    CHECK(DR::TaskResendable(od::RefusalText(s.code, s.message)));
    // the object is gone on the way: the words GoneIsDone looks for
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 9.0f);
    o = Walking(9.0f);
    o.targetPresent = false;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "invalid-target");
    ai::PlanStep row;
    row.kind = ai::PlanStepKind::Open;
    row.flags = ai::kPlanFlagGoneIsDone;
    CHECK(DR::GoneIsDone(&row, od::RefusalText(s.code, s.message)));
    // the bot stalls short of the object: unreachable after 8 s
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 9.0f);
    o = Walking(9.0f);
    s = Run(r, o, 60);
    CHECK(s.what == tk::Do::Fail && s.code == "unreachable");
    // the walk order failed in the engine
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 9.0f);
    o = Walking(9.0f);
    o.walkOrderFailed = true;
    o.walkOrderText = "fail:stay";
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "unreachable" && s.message.find("fail:stay") != std::string::npos);
    // the bot died: unavailable
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 9.0f);
    o = Walking(9.0f);
    o.botAvailable = false;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "unavailable");
    // used, no change within 4 s: failed, never "opened"
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f);
    o = Walking(2.0f);
    o.inRange = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct);
    r.baseline = tk::PackState(0, 1);
    tk::NoteActStart(r, true, false, "", "");
    o.objectState = tk::PackState(0, 1);
    s = Run(r, o, 30);
    CHECK(s.what == tk::Do::Fail && s.code == "failed" && s.message.find("no change") != std::string::npos);
    // the object vanished while it was used
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f);
    o = Walking(2.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    r.baseline = tk::PackState(0, 1);
    tk::NoteActStart(r, true, false, "", "");
    o.objectPresent = false;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.message.find("disappeared") != std::string::npos);
    // a start that is refused again and again ends with the newest refusal after RC::kActTries tries
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f);
    o = Walking(2.0f);
    o.inRange = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct);
    int begins = 1;
    tk::NoteActStart(r, false, false, "busy", "The bot is busy casting another spell.");
    for (int i = 0; i < 10 && s.what != tk::Do::Fail; ++i)
    {
        s = tk::Advance(r, o, RC::kTaskTickMs);
        if (s.what == tk::Do::BeginAct)
        {
            ++begins;
            tk::NoteActStart(r, false, false, "busy", "The bot is busy casting another spell.");
        }
    }
    CHECK(s.what == tk::Do::Fail && s.code == "busy" && begins == int(RC::kActTries));
    // a final refusal (the lock) answers at the next look without retries
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f);
    o = Walking(2.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    tk::NoteActStart(r, false, true, "no-item", "The bot does not carry the key or item that opens this lock.");
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "no-item");
    // in a fight the act is not retried (the task fails in-combat first)
    r = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f);
    o = Walking(2.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    tk::NoteActStart(r, false, false, "busy", "x");
    o.inCombat = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "in-combat");
}

// Uldaman leg 1 step 6: use Gni'kiv Medallion (7740) -> Staff of Prehistoria (7733). The item has nothing to walk to: the
// cast starts where the bot stands and the task ends when the cast is over, never by an object's state.
static void TestUseItem()
{
    tk::TaskRec r = tk::MakeRec(tk::Kind::Use, false, false, 7740, 0.0f);
    CHECK(r.state.kind == RC::TaskKind::Use);
    CHECK(!r.state.walks);                                  // nothing to walk to: the first look starts the cast
    tk::Obs o;
    o.botAvailable = true;
    o.inRange = true;                                       // the glue reports an in-place task in range at its first look
    tk::Step s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct);
    tk::NoteActStart(r, true, false, "", "");
    o.casting = true;
    CHECK(tk::Advance(r, o, RC::kTaskTickMs).what == tk::Do::Wait);   // the cast runs
    o.casting = false;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Succeed && s.message == "used");
    tk::TaskRec point = tk::MakeRec(tk::Kind::Use, false, false, 0, 9.0f, false, true);
    CHECK(point.state.walks);
    tk::Obs approach;
    approach.distance = 9.0f;
    CHECK(tk::Advance(point, approach, RC::kTaskTickMs).what == tk::Do::OrderWalk);
    approach.inRange = true;
    approach.distance = tk::kItemPointReach;
    approach.moving = true;
    CHECK(tk::Advance(point, approach, RC::kTaskTickMs).what == tk::Do::Wait);
    approach.moving = false;
    for (unsigned elapsed = RC::kTaskTickMs; elapsed < tk::kItemPointSettleMs; elapsed += RC::kTaskTickMs)
        CHECK(tk::Advance(point, approach, RC::kTaskTickMs).what == tk::Do::Wait);
    CHECK(tk::Advance(point, approach, RC::kTaskTickMs).what == tk::Do::BeginAct);
    // Between dispatch and BeginAct another player can summon the boss,
    // or the proof grid can become unreadable. A retry needs a fresh read.
    using TortoiseBots::run::ItemPointProof;
    using TortoiseBots::run::UniqueItemSummon;
    int casts = 0;
    auto cast = [&] { ++casts; return 1; };
    using TortoiseBots::run::LivingItemSummon;
    ItemPointProof proof{true, LivingItemSummon(2959, 247032, 247032, true, 45, 10)};
    CHECK(!LivingItemSummon(2959, 247032, 247032, false, 2, 10));
    CHECK(!LivingItemSummon(36, 247032, 247032, true, 45, 10));
    CHECK(!LivingItemSummon(2959, 247032, 247126, true, 2, 10));
    CHECK(proof.UseUnlessPresent(-1, 0, cast) == 0 && casts == 0);
    proof = {};
    CHECK(proof.UseUnlessPresent(-1, 0, cast) == -1 && casts == 0);
    proof = {true, false};
    CHECK(proof.UseUnlessPresent(-1, 0, cast) == 1 && casts == 1);
    proof.up = true;
    CHECK(proof.UseUnlessPresent(-1, 0, cast) == 0 && casts == 1);
    CHECK(UniqueItemSummon(2959, 247032));
    CHECK(!UniqueItemSummon(2959, 247126) && !UniqueItemSummon(36, 247032));
    tk::TaskRec moved = point;
    tk::NoteActStart(moved, false, true, "moving", "moving");
    approach.inRange = false;
    CHECK(tk::Advance(moved, approach, RC::kTaskTickMs).what == tk::Do::Fail);
    tk::NoteActStart(point, true, false, "", "");
    CHECK(tk::Advance(point, approach, RC::kTaskTickMs).what == tk::Do::Succeed);

    // An instant use (no current spell after the cast began) is over on the next look too.
    tk::TaskRec quick = tk::MakeRec(tk::Kind::Use, false, false, 7740, 0.0f);
    tk::Obs qo;
    qo.botAvailable = true;
    qo.inRange = true;
    CHECK(tk::Advance(quick, qo, RC::kTaskTickMs).what == tk::Do::BeginAct);
    tk::NoteActStart(quick, true, false, "", "");
    CHECK(tk::Advance(quick, qo, RC::kTaskTickMs).what == tk::Do::Succeed);
    // A dead bot still ends the task as unavailable, and a teleport after the cast is the item's own result (a hearthstone).
    tk::TaskRec dead = tk::MakeRec(tk::Kind::Use, false, false, 7740, 0.0f);
    tk::Obs ao;
    ao.botAvailable = false;
    tk::Advance(dead, ao, RC::kTaskTickMs);
    tk::NoteActStart(dead, true, false, "", "");
    s = tk::Advance(dead, ao, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && std::string(s.code) == RC::kCodeUnavailable);
    tk::TaskRec stone = tk::MakeRec(tk::Kind::Use, false, false, 6948, 0.0f);
    tk::Obs to;
    to.inRange = true;
    tk::Advance(stone, to, RC::kTaskTickMs);
    tk::NoteActStart(stone, true, false, "", "");
    to.botAvailable = false;
    to.teleporting = true;
    s = tk::Advance(stone, to, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Succeed);
    // The core's failure for this cast is what reports a broken cast, even when the bar stood at the look before
    // it ended; the policy sends the order again (TaskResendable).
    tk::TaskRec cut = tk::MakeRec(tk::Kind::Use, false, false, 7740, 0.0f);
    tk::Obs co;
    co.botAvailable = true;
    co.inRange = true;
    CHECK(tk::Advance(cut, co, RC::kTaskTickMs).what == tk::Do::BeginAct);
    tk::NoteActStart(cut, true, false, "", "");
    co.casting = true;
    CHECK(tk::Advance(cut, co, RC::kTaskTickMs).what == tk::Do::Wait);   // the bar is up
    co.casting = false;
    co.castInterrupted = true;                                          // the core broke it as the bar ended
    s = tk::Advance(cut, co, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && std::string(s.code) == RC::kCodeFailed);
    CHECK(s.message == std::string(tk::ItemCastInterruptedText()));
    // A bar that ran to its end with no failure is a use, however many looks it took.
    tk::TaskRec full = tk::MakeRec(tk::Kind::Use, false, false, 7740, 0.0f);
    tk::Obs fo;
    fo.botAvailable = true;
    fo.inRange = true;
    CHECK(tk::Advance(full, fo, RC::kTaskTickMs).what == tk::Do::BeginAct);
    tk::NoteActStart(full, true, false, "", "");
    fo.casting = true;
    for (int i = 0; i < 4; ++i)
        CHECK(tk::Advance(full, fo, RC::kTaskTickMs).what == tk::Do::Wait);
    fo.casting = false;
    CHECK(tk::Advance(full, fo, RC::kTaskTickMs).what == tk::Do::Succeed);
    // An item use runs on a module bot only: a player's character never starts the cast.
    tk::TaskRec player = tk::MakeRec(tk::Kind::Use, false, false, 7740, 0.0f);
    tk::Obs po;
    po.botAvailable = true;
    po.inRange = true;
    po.hostBot = false;
    s = tk::Advance(player, po, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && std::string(s.code) == RC::kCodeUnavailable);
    CHECK(s.message.find("never on a player's character") != std::string::npos);
}

static void TestGoober()
{
    // The Defias Cannon: the goober's script answers the use and its own state does not change: delivered = used, once the settle time has passed, and only then
    tk::TaskRec r = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f, true);
    tk::Obs o = Walking(2.0f);
    o.inRange = true;
    CHECK(tk::Advance(r, o, RC::kTaskTickMs).what == tk::Do::BeginAct);
    r.baseline = tk::PackState(0, 1);
    tk::NoteActStart(r, true, false, "", "");
    o.objectState = tk::PackState(0, 1);
    tk::Step s;
    int looks = 0;
    do
    {
        s = tk::Advance(r, o, RC::kTaskTickMs);
        ++looks;
    } while (s.what == tk::Do::Wait && looks < 40);
    CHECK(s.what == tk::Do::Succeed && s.message.compare(0, 5, "used:") == 0 && s.message != "opened");
    CHECK(looks >= int(tk::kScriptSettleMs / RC::kTaskTickMs));
    // a door is never reported "used" without its state changing
    tk::TaskRec door = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f, false);
    tk::Obs d = Walking(2.0f);
    d.inRange = true;
    tk::Advance(door, d, RC::kTaskTickMs);
    door.baseline = tk::PackState(0, 1);
    tk::NoteActStart(door, true, false, "", "");
    d.objectState = tk::PackState(0, 1);
    s = Run(door, d, 30);
    CHECK(s.what == tk::Do::Fail && s.code == "failed");
    // a goober that vanished is no success
    tk::TaskRec g2 = tk::MakeRec(tk::Kind::Open, false, false, 0, 2.0f, true);
    tk::Obs e = Walking(2.0f);
    e.inRange = true;
    tk::Advance(g2, e, RC::kTaskTickMs);
    tk::NoteActStart(g2, true, false, "", "");
    e.objectPresent = false;
    s = tk::Advance(g2, e, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail);
}

static void TestLoot()
{
    // a boss corpse, the whole window: money and an item
    tk::TaskRec r = tk::MakeRec(tk::Kind::Loot, true, true, 0, 3.0f);
    tk::Obs o = Walking(3.0f);
    o.inRange = true;
    tk::Step s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct);
    tk::NoteActStart(r, true, false, "", "");
    o.watchFound = true;
    CHECK(tk::Advance(r, o, RC::kTaskTickMs).what == tk::Do::Wait);   // the window is not closed yet
    o.windowFinished = true;
    o.itemsTaken = 1;
    o.looted = "5397:1,copper:30";
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Succeed && s.message == "5397:1,copper:30");
    // the ordered item was not in the window
    r = tk::MakeRec(tk::Kind::Loot, true, true, 5397, 3.0f);
    o = Walking(3.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    tk::NoteActStart(r, true, false, "", "");
    o.watchFound = o.windowFinished = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.message.find("not in the loot") != std::string::npos);
    // the server refused the window
    r = tk::MakeRec(tk::Kind::Loot, true, true, 0, 3.0f);
    o = Walking(3.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    tk::NoteActStart(r, true, false, "", "");
    o.watchFound = o.windowFinished = o.windowRefused = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.message.find("refused") != std::string::npos);
    // the watch is lost: failed, not "looted"
    r = tk::MakeRec(tk::Kind::Loot, true, true, 0, 3.0f);
    o = Walking(3.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    tk::NoteActStart(r, true, false, "", "");
    o.watchFound = false;
    o.windowFinished = true;
    s = Run(r, o, 80);
    CHECK(s.what == tk::Do::Fail);                                    // never a success without the watch (it times out)
    // the act is refused for the loot rules: the policy's words move the order to another bot
    r = tk::MakeRec(tk::Kind::Loot, true, true, 0, 3.0f);
    o = Walking(3.0f);
    o.inRange = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    tk::NoteActStart(r, false, true, "failed", std::string("This corpse has ") + tk::LootRightsText() + " under the group's loot rules.");
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && DR::LootRefusalOpen(od::RefusalText(s.code, s.message)));
    CHECK(DR::LootRefusalOpen(std::string("failed: ") + tk::LootEmptyText() + " on this corpse."));
    // a chest: the window comes after the 5 s opening cast (the loot budget is 8 s from the cast's end)
    r = tk::MakeRec(tk::Kind::Loot, true, false, 5397, 3.0f);
    CHECK(r.state.actBudgetMs == RC::kLootWindowMs);
    // the whole task has a cap
    r = tk::MakeRec(tk::Kind::Loot, true, true, 0, 3.0f);
    o = Walking(3.0f);
    o.moving = true;
    r.state.walkBudgetMs = 1000000;
    s = Run(r, o, 400);
    CHECK(s.what == tk::Do::Fail);
}

static void TestChestCastBudget()
{
    // A locked chest's Opening cast runs inside the act stage: its 5 s are added on top of the 8 s window wait, so the stage does not time out while
    // the cast itself is still running (the Turtle BeginLootAct and ActBudgetAfterCast).
    tk::TaskRec r = tk::MakeRec(tk::Kind::Loot, true, false, 5397, 3.0f);
    r.state.stage = RC::TaskStage::Act;
    r.state.stageMs = 0;
    r.actStarted = true;
    tk::NoteActCast(r, 5000);
    CHECK(r.state.actBudgetMs == RC::kLootWindowMs + 5000);
    tk::Obs o;
    o.watchFound = true;
    o.windowFinished = false;
    tk::Step s;
    for (int i = 0; i < 9; ++i)
        s = tk::Advance(r, o, 1000);
    CHECK(s.what == tk::Do::Wait);                       // 9 s in: the 5 s cast and the window wait are not over, and the act is not answered as a timeout
    o.windowFinished = true;
    o.itemsTaken = 1;
    o.looted = "5397:1";
    s = tk::Advance(r, o, 250);
    CHECK(s.what == tk::Do::Succeed);
    // an instant act (no cast) keeps its budget
    tk::TaskRec door = tk::MakeRec(tk::Kind::Open, false, false, 0, 0.0f);
    uint32_t const before = door.state.actBudgetMs;
    tk::NoteActCast(door, 0);
    CHECK(door.state.actBudgetMs == before);
}

static void TestLootTimeoutEvidence()
{
    for (bool view : {false, true})
    {
        tk::TaskRec r = tk::MakeRec(tk::Kind::Loot, true, false, 7740, 3.0f);
        r.state.stage = RC::TaskStage::Act;
        r.actStarted = true;
        tk::Obs o;
        o.inRange = true;
        o.watchFound = true;
        o.lootViewPresent = view;
        tk::Step s = Run(r, o, 80);
        CHECK(s.what == tk::Do::Fail && s.code == RC::kCodeTimeout);
        CHECK(s.message.find(view ? "loot-view=yes" : "loot-view=no") != std::string::npos);
        CHECK(s.message.find("items-taken=0") != std::string::npos);
        CHECK(s.message.find("open-spell=0, cast-seen=no") != std::string::npos);
    }
    // #874: a cast seen at any look is kept for the timeout's evidence, with the spell the act started.
    tk::TaskRec r = tk::MakeRec(tk::Kind::Loot, true, false, 7740, 3.0f);
    r.state.stage = RC::TaskStage::Act;
    r.actStarted = true;
    r.openSpell = 6477;
    tk::Obs o;
    o.inRange = true;
    o.watchFound = true;
    o.openingCastActive = true;
    tk::Advance(r, o, RC::kTaskTickMs);
    o.openingCastActive = false;
    tk::Step s = Run(r, o, 80);
    CHECK(s.what == tk::Do::Fail && s.code == RC::kCodeTimeout);
    CHECK(s.message.find("cast-active=no") != std::string::npos);
    CHECK(s.message.find("open-spell=6477, cast-seen=yes") != std::string::npos);
}

// #874: a chest the loot code refuses answers with the condition by name, not a list of guesses.
static void TestLootRefusalText()
{
    std::string const bags = tk::LootRefusalText("bags-full");
    CHECK(bags.find("bags are full") != std::string::npos && bags.find("(refused: bags-full)") != std::string::npos);
    CHECK(tk::LootRefusalText("not-for-quest").find("quest-only") != std::string::npos);
    CHECK(tk::LootRefusalText("in-use").find("(refused: in-use)") != std::string::npos);
    // #1008: the policy ends an item-less loot step on exactly these words (DungeonRun::LootQuestOnlyText), and on no other refusal.
    CHECK(DR::LootQuestOnlyText(std::string("failed: ") + tk::LootRefusalText("not-for-quest")));
    CHECK(DR::LootQuestOnlyText(std::string("failed: ") + tk::LootRefusalText("no-quest-items")));
    for (char const* why : {"bags-full", "in-use", "key-missing", "no-skill", "no-object", "bone-chew-toy", ""})
        CHECK(!DR::LootQuestOnlyText(tk::LootRefusalText(why)));
    CHECK(tk::LootRefusalText("bone-chew-toy").find("(refused: bone-chew-toy)") != std::string::npos);
    CHECK(tk::LootRefusalText("").find("(refused: unknown)") != std::string::npos);
    CHECK(tk::LootRefusalText("bags-full").find(" or ") == std::string::npos);
}

static void TestTargets()
{
    uint64_t key = 0;
    CHECK(!tk::PickEntryTarget({}, key));
    CHECK(!tk::PickEntryTarget({ { 7, 5.5f } }, key));                       // beyond 5 yd of the row: not it, never another object of the entry
    CHECK(tk::PickEntryTarget({ { 7, 4.9f }, { 8, 0.4f }, { 9, 2.0f } }, key) && key == 8);
    CHECK(tk::PickEntryTarget({ { 9, 1.0f }, { 4, 1.0f } }, key) && key == 4);   // equal distance: the lowest key
    CHECK(tk::NotFoundText(17153).find("17153") != std::string::npos);
    // #1018: the words of a gossip NPC the instance script still holds (the policy reads the mark, the distance and the respawn part).
    {
        std::string const dead = tk::GossipNpcWhereText("Weegli Blastfuse", 7607, false, 58.4f, 1883.9f, 1263.5f, 41.6f, 3600);
        CHECK(dead == " A dead one: Weegli Blastfuse (7607) lies dead 58 yd away at 1883.9 1263.5 41.6 and respawns in 3600 s (spawn timer).");
        CHECK(tk::GossipNpcWhereText("Weegli Blastfuse", 7607, false, 3.0f, 1.0f, 2.0f, 3.0f, 0).find("(no respawn timer).") != std::string::npos);
        std::string const alive = tk::GossipNpcWhereText("Weegli Blastfuse", 7607, true, 58.4f, 1883.9f, 1263.5f, 41.6f, 0);
        CHECK(alive == " Instance script: Weegli Blastfuse (7607) stands alive 58 yd away at 1883.9 1263.5 41.6.");
        CHECK(alive.find("lies dead") == std::string::npos);
    }
}

static void TestExecutorTexts()
{
    // The answers the executor builds: "<code>: <text>", and an accepted task order names its bot.
    CHECK(od::RefusalText("unsupported", tk::UseUnsupportedText()).compare(0, 12, "unsupported:") == 0);
    CHECK(od::AckText("bot:Mtank", 1) == "bot:Mtank 1");
    // the stand: 1.5 yd short of the object on the bot's side
    RC::Point3 const p = RC::StandingPoint(0.0f, 10.0f, 0.0f, 0.0f, 3.0f);
    CHECK(std::fabs(p.y - 1.5f) < 0.001f && std::fabs(p.z - 3.0f) < 0.001f);
}

// WC: the gossip task of the Naralex event. The act is over at once (the core runs the choice inside the select handler), the payload is the menu line
// the matcher picked, and the two refusal texts are GossipOrder's own.
static void TestGossip()
{
    tk::TaskRec rec = tk::MakeRec(tk::Kind::Gossip, false, false, 0, 3.0f);
    CHECK(rec.state.kind == RC::TaskKind::Gossip);
    tk::Obs o;
    o.botAvailable = true;
    o.inRange = true;
    o.distance = 3.0f;
    tk::Step begin = tk::Advance(rec, o, 500);
    CHECK(begin.what == tk::Do::BeginAct);              // in range: the gossip act starts at once
    tk::NoteActStart(rec, true, false, "", "");
    rec.gossipPicked = "Let the event begin!";
    tk::Step step = tk::Advance(rec, o, 500);
    CHECK(step.what == tk::Do::Succeed && step.message == "Let the event begin!");
    // not started yet: the walk stage keeps it waiting, the act stage answers once it started
    tk::TaskRec walk = tk::MakeRec(tk::Kind::Gossip, false, false, 0, 12.0f);
    tk::Obs far;
    far.distance = 12.0f;
    tk::Step s2 = tk::Advance(walk, far, 500);
    CHECK(s2.what != tk::Do::Succeed);
    // the grammar the policy sends: "gossip <entry> <bot> <index>"
    od::Parsed p = Parse("gossip 3678 Mtank 1");
    CHECK(p.verb == od::Verb::Gossip && p.task.verb == tk::Verb::Gossip && p.task.bot == "Mtank");
    CHECK(p.task.gossip.entry == 3678 && p.task.gossip.byIndex && p.task.gossip.index == 1);
    // the target is the NPC by entry, never a handle of an earlier read (Shadowfang Keep, 2026-11-23: refused invalid-target)
    CHECK(p.task.spec.ByEntry() && p.task.spec.entry == 3678 && !p.task.spec.hasPoint);
    Parse("gossip 3678 Mtank 0", false);
    Parse("gossip 3678 Mtank 16", false);
    Parse("gossip 0 Mtank 1", false);
    Parse("gossip 3678 1", false);
    p = Parse("gossip 3678 Mtank \"Let the event begin!\"");
    CHECK(!p.task.gossip.byIndex && p.task.gossip.text == "Let the event begin!");
    // the matcher: by index (1-based), and a service line is never picked
    std::vector<TortoiseBots::GossipOrder::Option> menu(2);
    menu[0].text = "Let the event begin!";
    menu[0].sender = 202;
    menu[1].text = "Let me browse your goods.";
    menu[1].icon = 1;             // GOSSIP_OPTION_VENDOR
    TortoiseBots::GossipOrder::Request byIndex;
    byIndex.byIndex = true;
    byIndex.index = 1;
    TortoiseBots::GossipOrder::Match m = TortoiseBots::GossipOrder::MatchOption(menu, byIndex);
    CHECK(m.ok && m.listIndex == 0);
    byIndex.index = 2;
    m = TortoiseBots::GossipOrder::MatchOption(menu, byIndex);
    CHECK(!m.ok && m.code == std::string(TortoiseBots::GossipOrder::kCodeNoOption));
    TortoiseBots::GossipOrder::Request byText;
    byText.text = "begin";
    m = TortoiseBots::GossipOrder::MatchOption(menu, byText);
    CHECK(m.ok && m.listIndex == 0);
}

static void TestGossipAndCommanderP6()
{
    namespace GO = ::TortoiseBots::GossipOrder;
    // Plain gossip option vs service option (vendor = 3) vs coded option:
    std::vector<GO::Option> menu = {
        tk::MakeGossipOption("Open the gate", 0, false),
        tk::MakeGossipOption("Browse your goods.", 3, false),
        tk::MakeGossipOption("Enter secret code", 0, true),
    };
    GO::Request req;
    req.entry = 7607;
    req.bot = "Mtank";
    // Valid plain option by 1-based index:
    req.byIndex = true;
    req.index = 1;
    GO::Match m = GO::MatchOption(menu, req);
    CHECK(m.ok && m.listIndex == 0);
    // Service option refused:
    req.index = 2;
    m = GO::MatchOption(menu, req);
    CHECK(!m.ok && m.code == GO::kCodeNoOption);
    // Coded option refused:
    req.index = 3;
    m = GO::MatchOption(menu, req);
    CHECK(!m.ok && m.code == GO::kCodeNoOption);
    // Out-of-bounds option id refused (never selected):
    req.index = 99;
    m = GO::MatchOption(menu, req);
    CHECK(!m.ok && m.code == GO::kCodeNoOption);
    // By text:
    req.byIndex = false;
    req.text = "open the gate";
    m = GO::MatchOption(menu, req);
    CHECK(m.ok && m.listIndex == 0);

    // Gossip task walk -> BeginAct -> final refusal (invalid option) or timeout:
    tk::TaskRec g = tk::MakeRec(tk::Kind::Gossip, false, false, 0, 12.0f);
    tk::Obs o = Walking(12.0f);
    CHECK(tk::Advance(g, o, RC::kTaskTickMs).what == tk::Do::OrderWalk);
    o.inRange = true;
    o.distance = 2.0f;
    CHECK(tk::Advance(g, o, RC::kTaskTickMs).what == tk::Do::BeginAct);
    tk::NoteActStart(g, false, true, GO::kCodeNoOption, "No option 99.");
    tk::Step s = tk::Advance(g, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == GO::kCodeNoOption);

    // Already-looted corpse / empty loot -> ERR (never ACK):
    tk::TaskRec emptyLoot = tk::MakeRec(tk::Kind::Loot, true, true, 0, 2.0f);
    tk::Obs lo = Walking(2.0f);
    lo.inRange = true;
    CHECK(tk::Advance(emptyLoot, lo, RC::kTaskTickMs).what == tk::Do::BeginAct);
    tk::NoteActStart(emptyLoot, false, true, RC::kCodeFailed, std::string(tk::LootEmptyText()) + " on this corpse.");
    s = tk::Advance(emptyLoot, lo, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == RC::kCodeFailed && s.message.find(tk::LootEmptyText()) != std::string::npos);

    // The core's database options carry sender = menu id and action = order index, so the option's TYPE is what tells a service line:
    // a binder (inn), auctioneer, battlemaster and stablemaster line are all refused, a plain line beside them is picked.
    std::vector<GO::Option> db = {
        tk::MakeGossipOption("Make this inn your home", 5, false),     // GossipOptionNpc::Binder
        tk::MakeGossipOption("I want to browse your goods", 10, false), // Auctioneer
        tk::MakeGossipOption("I wish to fight in the battlegrounds", 9, false),
        tk::MakeGossipOption("I want to stable my pet", 12, false),
        tk::MakeGossipOption("Let the event begin!", 0, false),
    };
    GO::Request svc;
    svc.entry = 3678;
    svc.bot = "Mtank";
    svc.byIndex = true;
    for (std::uint32_t i = 1; i <= 4; ++i)
    {
        svc.index = i;
        GO::Match const sm = GO::MatchOption(db, svc);
        CHECK(!sm.ok && sm.code == GO::kCodeNoOption);
    }
    svc.index = 5;
    GO::Match const okm = GO::MatchOption(db, svc);
    CHECK(okm.ok && okm.listIndex == 4);

    // Verb names:
    CHECK(std::string(tk::VerbName(tk::Verb::Gossip)) == "gossip");
    CHECK(std::string(tk::VerbName(tk::Verb::Use)) == "use");
}

static void TestRunRitual()
{
    namespace R = tk::ritual;
    R::State s;
    R::Observation o;
    CHECK(R::Advance(s, o, 3, 250).action == R::Action::Gather);
    CHECK(s.used == 0);
    o.allReady = true;
    for (unsigned i = 0; i < 3; ++i)
    {
        o.uniqueUsers = i;
        CHECK(R::Advance(s, o, 3, 250).action == R::Action::Use);
        R::Used(s, 3);
    }
    // A persistent altar clears its users before the next observation.
    o.uniqueUsers = 0;
    CHECK(R::Advance(s, o, 3, 250).action == R::Action::Wait);
    o.eventStarted = true;
    o.eventReset = false;
    o.inCombat = true;
    CHECK(R::Advance(s, o, 3, 250).action == R::Action::Done);
    o.valid = false;
    CHECK(R::Advance(s, o, 3, 250).action == R::Action::Fail);
    for (unsigned bad = 0; bad < 6; ++bad)
    {
        R::State fresh;
        R::Observation obs;
        obs.allReady = true;
        if (bad == 0) obs.valid = false;
        if (bad == 1) obs.inCombat = true;
        if (bad == 2) obs.eventReset = false;
        if (bad == 3) obs.eventStarted = true; // not our final use
        if (bad == 4) obs.uniqueUsers = 1;    // foreign or stale participant
        CHECK(R::Advance(fresh, obs, 3, bad == 5 ? R::kGatherMs : 250).action == R::Action::Fail);
    }
    R::State interrupted;
    R::Observation joined;
    joined.allReady = true;
    CHECK(R::Advance(interrupted, joined, 3, 250).action == R::Action::Use);
    R::Used(interrupted, 3);
    // The core refused the use: count did not advance.
    CHECK(R::Advance(interrupted, joined, 3, 250).action == R::Action::Fail);
    joined.uniqueUsers = 1;
    joined.allReady = false;
    CHECK(R::Advance(interrupted, joined, 3, 250).action == R::Action::Fail);
    R::State noEvent;
    for (int i = 0; i < 3; ++i) R::Used(noEvent, 3);
    R::Observation silent;
    CHECK(R::Advance(noEvent, silent, 3, R::kConfirmMs).action == R::Action::Fail);

    RC::RitualHoldSet holds;
    CHECK(holds.Reserve(11, 1));
    CHECK(holds.Claimed(11) && !holds.Holds(11)); // gathering can still move
    CHECK(!holds.Reserve(11, 2));
    holds.Hold(11); // a legacy holder cannot take a reservation
    CHECK(!holds.Holds(11));
    CHECK(holds.HoldReserved(11, 1));
    holds.ReleaseReserved(11, 2);
    CHECK(holds.Holds(11));
    holds.Release(11); // explicit replacement cancels the reservation
    CHECK(!holds.ReservedBy(11, 1));
    holds.Hold(11);
    holds.ReleaseReserved(11, 1); // old task cleanup cannot clear a new holder
    CHECK(holds.Holds(11));
    holds.Clear();
    CHECK(holds.Empty() && !holds.Claimed(11));
}

// uld-full-1200 step 121: the gather timeout names the members that stayed away, so the policy can retry once without
// them (DungeonRunPolicy.h RitualStep parses "Name <n> yd" between the parentheses).
static void TestRitualGatherTimeoutText()
{
    namespace R = tk::ritual;
    CHECK(R::GatherTimeoutText({}) == "ritual gathering timed out");
    CHECK(R::GatherTimeoutText({{"Ulrog", 22.7f}, {"Ulhun", 30.1f}}) ==
        "ritual gathering timed out (not at the altar: Ulrog 22.7 yd, Ulhun 30.1 yd)");
}

// PR #893 live check (Dec 5 2026): the Stone Keepers' event failed, the script put every keeper back
// frozen and left instance data 1 at FAIL (2) for good, and BeginRitualTask refused each retry `busy`
// because it accepted only NOT_STARTED: the run looped between the altar (step 121) and the hold (122).
static void TestRitualRetryFromFail()
{
    namespace R = tk::ritual;
    CHECK(R::EventAtRest(R::kEventNotStarted));
    CHECK(R::EventAtRest(R::kEventFail));
    CHECK(R::StartRefusal(R::kEventFail) == nullptr);
    CHECK(R::StartRefusal(R::kEventNotStarted) == nullptr);
    // An event under way or done is never started again.
    CHECK(R::StartRefusal(R::kEventInProgress) != nullptr);
    CHECK(R::StartRefusal(3) != nullptr);

    // The retry itself: gathered at FAIL, three uses, then the altar sets IN_PROGRESS.
    R::State s;
    R::Observation o;
    R::ObserveEvent(o, R::kEventFail, 3);
    CHECK(o.eventReset && !o.eventStarted);
    o.allReady = true;
    for (unsigned i = 0; i < 3; ++i)
    {
        o.uniqueUsers = i;
        CHECK(R::Advance(s, o, 3, 250).action == R::Action::Use);
        R::Used(s, 3);
    }
    o.uniqueUsers = 0;
    CHECK(R::Advance(s, o, 3, 250).action == R::Action::Wait); // still FAIL: waiting, not "not reset"
    R::ObserveEvent(o, R::kEventInProgress, 3);
    CHECK(o.eventStarted && !o.eventReset);
    CHECK(R::Advance(s, o, 3, 250).action == R::Action::Done);

    // A boss back home mid-gather (FAIL, then NOT_STARTED) is still at rest.
    R::State home;
    R::Observation h;
    h.allReady = true;
    R::ObserveEvent(h, R::kEventFail, 3);
    CHECK(R::Advance(home, h, 3, 250).action == R::Action::Use);
    R::Used(home, 3);
    h.uniqueUsers = 1;
    R::ObserveEvent(h, R::kEventNotStarted, 3);
    CHECK(R::Advance(home, h, 3, 250).action == R::Action::Use);
    // Someone else started it meanwhile: not ours.
    R::State other;
    R::Observation x;
    x.allReady = true;
    R::ObserveEvent(x, R::kEventInProgress, 3);
    CHECK(R::Advance(other, x, 3, 250).action == R::Action::Fail);
}

// PR #893 review: the gather walk's combat 'stay' is released on every ritual end while the walk is still the bot's last
// order, owned or not; only the spell interrupt needs ownership and the same command.
static void TestRitualEndReleasesTheWalk()
{
    namespace R = tk::ritual;
    // A bad end: the participant died, was stunned or moved away (not owned), its last order is still the walk.
    R::EndCleanup bad = R::EndRelease(false, true, 7, 7);
    CHECK(bad.releaseWalk && !bad.interruptCast);
    // The same with a newer command since (only the cast interrupt cares about that).
    bad = R::EndRelease(false, false, 7, 7);
    CHECK(bad.releaseWalk && !bad.interruptCast);
    // A good end, owned, same command, walk still last.
    R::EndCleanup good = R::EndRelease(true, true, 7, 7);
    CHECK(good.releaseWalk && good.interruptCast);
    // A newer order owns the bot: its stay is not the ritual's to clear.
    CHECK(!R::EndRelease(true, true, 7, 8).releaseWalk);
    CHECK(!R::EndRelease(false, true, 7, 8).releaseWalk);
    // No walk was ordered (the bot stood in range): nothing to release.
    CHECK(!R::EndRelease(true, true, 0, 0).releaseWalk);
    // Owned but on another command: no interrupt of a replacement order's spell.
    CHECK(!R::EndRelease(true, false, 7, 7).interruptCast);
}

// The quest step's two orders (DungeonRunPolicy.h QuestStep): the vendor buy and the hand-in, read by the same executor.
static void TestQuestGrammar()
{
    od::Parsed p = Parse("buy 9499 Mtank 11325 2");
    CHECK(p.verb == od::Verb::Buy && p.task.verb == tk::Verb::Buy && p.task.bot == "Mtank");
    CHECK(p.task.spec.ByEntry() && p.task.spec.entry == 9499 && !p.task.spec.hasPoint);
    CHECK(p.task.itemId == 11325 && p.task.count == 2);
    Parse("buy 9499 Mtank 11325 0", false);
    Parse("buy 9499 Mtank 11325 256", false);
    Parse("buy 9499 Mtank 0 2", false);
    Parse("buy 9499 Mtank", false);
    p = Parse("quest 9503 Mtank 4295");
    CHECK(p.verb == od::Verb::Quest && p.task.verb == tk::Verb::Quest && p.task.bot == "Mtank");
    CHECK(p.task.spec.ByEntry() && p.task.spec.entry == 9503 && p.task.itemId == 4295);
    Parse("quest 9503 Mtank", false);
    Parse("quest 0 Mtank 4295", false);
    Parse("quest 9503 Mtank 0", false);
    CHECK(std::string(tk::VerbName(tk::Verb::Buy)) == "buy");
    CHECK(std::string(tk::VerbName(tk::Verb::Quest)) == "quest");
    // Both walk around an NPC and answer Done inside BeginAct: the object task's walk machine carries them.
    CHECK(tk::MakeRec(tk::Kind::Buy, false, false, 11325, 3.0f).state.kind == RC::TaskKind::Open);
    CHECK(tk::MakeRec(tk::Kind::Quest, false, false, 4295, 3.0f).state.kind == RC::TaskKind::Open);
}

// An NPC that walked out of range after a refused act: the task walks to its current position again a bounded number
// of times instead of spending its act tries in place.
static void TestBuyRewalkAndVendorPrice()
{
    tk::TaskRec r = tk::MakeRec(tk::Kind::Buy, false, false, 11325, 3.0f);
    tk::Obs o;
    o.inRange = true;
    o.distance = 3.0f;
    tk::Step s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct && r.state.stage == RC::TaskStage::Act);
    tk::NoteActStart(r, false, false, RC::kCodeUnreachable, "The bot is not within the vendor's interaction range.");
    tk::Obs away = o;
    away.inRange = false;
    away.distance = 8.0f;
    for (uint32_t i = 0; i < tk::kActRewalks; ++i)
    {
        s = tk::Advance(r, away, RC::kTaskTickMs);
        CHECK(s.what == tk::Do::OrderWalk && r.state.stage == RC::TaskStage::Walk && r.rewalks == i + 1);
        CHECK(r.actTries == 0);
        s = tk::Advance(r, o, RC::kTaskTickMs);
        CHECK(s.what == tk::Do::BeginAct && r.state.stage == RC::TaskStage::Act);
        tk::NoteActStart(r, false, false, RC::kCodeUnreachable, "The bot is not within the vendor's interaction range.");
    }
    s = tk::Advance(r, away, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == RC::kCodeUnreachable &&
        s.message == "The bot is not within the vendor's interaction range.");

    // A terminal purchase failure (no money, out of stock) stays failed when the vendor walks out of range:
    // the next look answers with the refusal instead of walking back and buying again.
    r = tk::MakeRec(tk::Kind::Buy, false, false, 11325, 3.0f);
    o = tk::Obs();
    o.inRange = true;
    o.distance = 3.0f;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct && r.state.stage == RC::TaskStage::Act);
    tk::NoteActStart(r, false, true, "no-money", "The bot carries 340 copper; 2 x item 11325 cost 1200 copper at this vendor.");
    s = tk::Advance(r, away, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "no-money" &&
        s.message == "The bot carries 340 copper; 2 x item 11325 cost 1200 copper at this vendor.");
    CHECK(r.rewalks == 0 && r.state.stage == RC::TaskStage::Act);

    r = tk::MakeRec(tk::Kind::Buy, false, false, 11325, 3.0f);
    o.inRange = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct);
    tk::NoteActStart(r, false, true, "out-of-stock",
        "The vendor sold 1 of the 2 11325 asked for and has no more in stock right now; the rest waits for a restock.");
    s = tk::Advance(r, away, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::Fail && s.code == "out-of-stock" &&
        s.message.find("sold 1 of the 2") != std::string::npos);
    CHECK(r.rewalks == 0);

    // A retryable refusal that is not out-of-range is retried in place, never walked.
    r = tk::MakeRec(tk::Kind::Buy, false, false, 11325, 3.0f);
    o.inRange = true;
    s = tk::Advance(r, o, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct);
    tk::NoteActStart(r, false, false, "busy", "The bot is busy casting another spell.");
    s = tk::Advance(r, away, RC::kTaskTickMs);
    CHECK(s.what == tk::Do::BeginAct && r.rewalks == 0);

    // The affordability estimate matches the core's charge: reputation discount, the vendor-price aura, the
    // classic legacy percentage and the one-copper floor, in the core's order.
    CHECK(tk::VendorUnitPrice(600, 1, 1.0f) == 600);
    CHECK(tk::VendorUnitPrice(600, 1, 0.9f) == 540);
    CHECK(tk::VendorUnitPrice(1, 5, 1.0f) == 1);
    CHECK(tk::VendorUnitPrice(100, 3, 1.0f) == 34);
    CHECK(tk::VendorUnitPrice(100, 1, 1.0f, 10.0f) == 90);
    CHECK(tk::VendorUnitPrice(100, 1, 1.0f, 10.0f, 10) == 99);
    CHECK(tk::VendorUnitPrice(100, 1, 1.0f, 0.0f, -25) == 75);
    CHECK(tk::VendorUnitPrice(100, 1, 0.9f, 10.0f, -10) == 73);
    CHECK(tk::VendorUnitPrice(100, 1, 1.0f, 100.0f) == 1);
    CHECK(tk::VendorUnitPrice(105, 1, 0.5f) == 52);
    std::string const money = tk::VendorMoneyShortText("Rnwar", 340, 2, 11325, 1200);
    CHECK(money.find("Rnwar") != std::string::npos);
    CHECK(money.find("340") != std::string::npos);
    CHECK(money.find("1200") != std::string::npos);
    CHECK(money.find("2 x item 11325") != std::string::npos);
    CHECK(money.size() <= 255);
}

static void TestCaveBring()
{
    std::vector<std::uint64_t> ids{11, 22, 33};
    std::vector<int> bots{11, 33, 22}, moved;
    auto identify = [](int bot) { return bot; };
    int busy = 22;
    auto ready = [&](int bot) { return bot != busy; };
    auto move = [&](int bot) { moved.push_back(bot); return true; };
    CHECK(!tk::BringPortalParty(ids, bots, 11, identify, ready, move));
    busy = 0;
    CHECK(!tk::BringPortalParty(ids, bots, 44, identify, ready, move));
    CHECK(!tk::BringPortalParty(ids, std::vector<int>{11, 22, 22}, 11, identify, ready, move));
    CHECK(!tk::BringPortalParty(ids, std::vector<int>{11, 22, 44}, 11, identify, ready, move));
    CHECK(moved.empty());
    CHECK(tk::BringPortalParty(ids, bots, 11, identify, ready, move) == 3);
    CHECK(moved == std::vector<int>({33, 22, 11}));
    CHECK(tk::BringPortalParty(ids, bots, 11, identify, ready, [](int bot) { return bot != 22; }) == 1);
}

static void TestPortalClicks()
{
    std::vector<std::uint64_t> const sent{11, 22};
    std::vector<int> clicks;
    auto identify = [](int id) { return id; };
    auto click = [&](int id) { clicks.push_back(id); return true; };
    CHECK(!tk::ClickPortalParty(sent, std::vector<int>{11}, identify, click));
    CHECK(!tk::ClickPortalParty(sent, std::vector<int>({11, 33}), identify, click));
    CHECK(!tk::ClickPortalParty(sent, std::vector<int>({11, 11}), identify, click));
    CHECK(clicks.empty());
    CHECK(tk::ClickPortalParty(sent, std::vector<int>({22, 11}), identify, [](int) { return false; }) == 0);
    CHECK(tk::ClickPortalParty(sent, std::vector<int>({22, 11}), identify, [](int id) { return id == 22; }) == 1);
    CHECK(tk::ClickPortalParty(sent, std::vector<int>({22, 11}), identify, click) == 2);
    CHECK(clicks == std::vector<int>({22, 11}));
}

static void TestPlayerLedFollowerTaskOwnership()
{
    // Bot-led: tank lead is owned directly; follower needs commander == lead.
    CHECK(tk::RunTaskBotOwned(false, true, false, false));
    CHECK(tk::RunTaskBotOwned(false, false, false, true));
    CHECK(!tk::RunTaskBotOwned(false, false, false, false));

    // Player-led: tank and accepted followers keep human commander; unaccepted joiners or lost bindings are rejected.
    CHECK(tk::RunTaskBotOwned(true, true, false, true));
    CHECK(!tk::RunTaskBotOwned(true, true, false, false));
    CHECK(tk::RunTaskBotOwned(true, false, true, true));
    CHECK(!tk::RunTaskBotOwned(true, false, false, true));
    CHECK(!tk::RunTaskBotOwned(true, false, true, false));

    // Task retirement matches only the abandoned carrier and source order.
    CHECK(tk::MatchesTaskCancel("Healy", "loot 0x1 Healy 11885", "Healy", "loot 0x1 Healy 11885"));
    CHECK(!tk::MatchesTaskCancel("Healy", "loot 0x2 Healy 7741", "Healy", "loot 0x1 Healy 11885"));
    CHECK(!tk::MatchesTaskCancel("Tanky", "loot 0x1 Healy 11885", "Healy", "loot 0x1 Healy 11885"));
    CHECK(!tk::MatchesTaskCancel("Healy", "loot 0x1 Healy 11885", "", "loot 0x1 Healy 11885"));
    CHECK(!tk::MatchesTaskCancel("Healy", "loot 0x1 Healy 11885", "Healy", ""));
}

int main()
{
    TestCaveBring();
    TestPortalClicks();
    TestRunRitual();
    TestRitualGatherTimeoutText();
    TestRitualEndReleasesTheWalk();
    TestRitualRetryFromFail();
    TestGrammar();
    TestGossip();
    TestMethod();
    TestStartBags();
    TestLock();
    TestDoor();
    TestDoorFailures();
    TestGoober();
    TestUseItem();
    TestLoot();
    TestLootRefusalText();
    TestChestCastBudget();
    TestLootTimeoutEvidence();
    TestTargets();
    TestExecutorTexts();
    TestGossip();
    TestGossipAndCommanderP6();
    TestQuestGrammar();
    TestBuyRewalkAndVendorPrice();
    TestPlayerLedFollowerTaskOwnership();
    std::printf("test_run_tasks: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
