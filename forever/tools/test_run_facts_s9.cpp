// Standalone check of package F9 (object, wait and task facts, forever/src/host/run/TbRunFactsPure.h): no game types, no server.
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_run_facts_s9.cpp -o /tmp/test_run_facts_s9 && /tmp/test_run_facts_s9
//
// A small Deadmines-shaped plan (a door to open, a door to wait for, a chest to loot, the cannon to open with its item, a door the cannon blows, a clear
// wait) is read by the glue's pure half with a scripted world, and the run leader's own decision header (DungeonRun::Tick) is fed the result: the facts must
// give the orders and the step ends the policy expects (open / loot orders, the wait_object state words, wait_clear, the carrier and the item rules).
#include "forever/src/host/run/TbRunFactsPure.h"
#include "forever/src/host/run/TbRunTasksPure.h"

#include <cstdio>
#include <memory>

using namespace TortoiseBots;
using namespace TortoiseBots::DungeonRun;
namespace fx = TortoiseBots::run::facts;
namespace tk = TortoiseBots::run::tasks;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

namespace
{
enum Index : std::size_t { kOpenDoor = 0, kWaitDoor, kLootChest, kOpenCannon, kWaitBlast, kWaitClear, kOpenProof, kAfterProof, kSteps };

std::shared_ptr<ai::DungeonPlanTable> MakePlan()
{
    auto table = std::make_shared<ai::DungeonPlanTable>();
    table->AddPlan("s9test", 36);
    table->AddLeg("s9test", 0, "doors");
    auto add = [&](std::uint16_t seq, char const* kind, std::uint32_t entry, float x, float y, float z, float radius, std::uint32_t item, std::uint32_t param,
                   std::uint32_t timeoutS) {
        PlanStep step;
        step.leg = 0;
        step.seq = seq;
        ai::ParsePlanStepRowKind(kind, step.kind, step.exactLaunch, step.openProof);
        step.entry = entry;
        step.x = x; step.y = y; step.z = z;
        step.radius = radius;
        step.item = item;
        step.param = param;
        step.timeoutS = std::uint16_t(timeoutS);
        auto refusal = table->AddStep("s9test", step);
        if (refusal != ai::PlanStepRefusal::None)
            std::printf("step %u refused\n", seq);
    };
    add(0, "open", 17153, 10, 0, 0, 0, 0, 0, 0);
    add(1, "wait_object", 17153, 10, 0, 0, 0, 0, 1, 60);
    add(2, "loot", 17155, 20, 0, 0, 0, 5397, 0, 0);
    add(3, "open", 16398, 20, 5, 0, 0, 5397, 0, 0);
    add(4, "wait_object", 16397, 22, 8, 0, 0, 0, 2, 60);
    add(5, "wait_clear", 0, 30, 0, 0, 15, 0, 0, 90);
    // Sunken Temple's first statue: used by `open`, done when the light 148883 stands within 10 yd (#1035)
    {
        PlanStep step;
        step.leg = 0;
        step.seq = 6;
        ai::ParsePlanStepRowKind("open_proof", step.kind, step.exactLaunch, step.openProof);
        step.entry = 148830;
        step.x = 40; step.y = 0; step.z = 0;
        step.radius = 10;
        step.entries = { 148883 };
        if (table->AddStep("s9test", step) != ai::PlanStepRefusal::None)
            std::printf("open_proof step refused\n");
    }
    add(7, "move", 0, 50, 0, 0, 0, 0, 0, 0);
    table->Seal();
    return table;
}

// The scripted world: what the core reader would see.
class World : public fx::StepWorld
{
public:
    fx::ObjectObs object;
    std::vector<fx::ClearObs> hostiles;
    fx::TaskView view;
    int retired = 0;
    bool bags = true;
    std::set<std::string> notKnown;

    fx::PathObs PathFromLead(float, float, float) override { return fx::PathObs(); }
    bool LeadSees(float, float, float) override { return true; }
    std::vector<fx::CreatureObs> CreaturesOfEntry(std::uint32_t, float) override { return {}; }
    bool OwnBoss(ai::PlanStep const&, fx::OwnBossObs&) override { return false; }
    bool BossSpawns(ai::PlanStep const&, std::vector<fx::BossSpawnObs>&) override { return false; }
    void HopCandidates(float, float, float, float, std::vector<fx::HopObs>&) override {}
    bool GroundUnder(fx::CreatureObs const&, float, float&) override { return false; }
    void HostilesNear(float, std::vector<fx::ForwardObs>&) override {}
    fx::ObjectObs ObjectAt(ai::PlanStep const&) override { return object; }
    fx::ProofObs proof;
    fx::ProofObs ProofAt(ai::PlanStep const&) override { return proof; }
    fx::ObjectObs ObjectNear(std::uint32_t, float, float, float, float) override { return object; }
    void ClearHostiles(float, std::vector<fx::ClearObs>& out) override { out = hostiles; }
    bool TaskBags(ai::PlanStep const& step, fx::TaskView& out) override
    {
        if (!bags)
            return false;
        out = view;
        out.inputs.clear();
        out.inputs.push_back(step.kind == ai::PlanStepKind::Open || step.kind == ai::PlanStepKind::UseOn ? step.item : step.entry);
        if (step.param)
            out.inputs.push_back(step.param);
        return true;
    }
    void RetireTask() override
    {
        ++retired;
        RetireOrder(const_cast<Run&>(*runRef));
        view.taskCarrierKey = 0;
        view.reply = 0;
        view.replyText.clear();
    }
    void NotKnown(char const* field) override { notKnown.insert(field); }
    Run const* runRef = nullptr;
};

fx::BagObs Bag(char const* name, std::uint64_t key, bool hasItem5397 = false)
{
    fx::BagObs b;
    b.fact.name = name;
    b.fact.guid = key;
    b.hasStepItem = hasItem5397;
    if (hasItem5397)
        b.fact.held.push_back(5397);
    return b;
}

// One tick's Facts for a lead standing at (x, y): the five-member party of the policy's own scenarios, the lead read, then the step.
void Read(Facts& f, World& w, Run& r, float x, float y)
{
    fx::Config cfg;
    fx::ApplyConfig(f, cfg);
    char const* names[5] = { "Mtank", "Mpriest", "Mdpsa", "Mdpsb", "Mdpsc" };
    std::vector<fx::PartyEntry> party;
    for (int i = 0; i < 5; ++i)
    {
        fx::PartyEntry e;
        e.name = names[i];
        e.isLead = i == 0;
        e.present = e.alive = true;
        e.healer = i == 1;
        e.dps = i >= 2;
        e.usesMana = i < 2;
        MemberFact& m = e.fact;
        m.name = e.name;
        m.yd = i == 0 ? 0.0f : 2.0f;
        m.x = x + m.yd; m.y = y; m.z = 0;
        m.tank = i == 0; m.healer = i == 1; m.core = i < 2; m.level = 22;
        m.actedMs = 0xFFFFFFFFu;
        party.push_back(e);
    }
    fx::RollUpParty(f, party);
    fx::LeadObs lo;
    lo.x = x; lo.y = y; lo.z = 0;
    lo.name = "Mtank";
    lo.ground.mmapLoaded = true;
    lo.iconsRead = true;
    fx::ReadLeadFacts(f, lo);
    f.pointLiquid = [](float, float, float) { return false; };
    fx::LeadView lead;
    lead.x = x; lead.y = y; lead.z = 0; lead.alive = true; lead.mapId = r.plan ? r.plan->map : 36; lead.name = "Mtank";
    w.runRef = &r;
    DungeonRun::MoveProbeCache probe;
    fx::ReadStepFacts(f, r, lead, probe, w);
}

// #312's review: a member out of the world is in deadNames (the run waits for it) and in absentNames (the death-loop
// count skips it); a dead member in the world is in deadNames only.
void TestAbsentMember()
{
    Facts f;
    std::vector<fx::PartyEntry> party(3);
    party[0].name = "Mtank"; party[0].present = party[0].alive = true; party[0].isLead = true;
    party[1].name = "Mmage"; party[1].present = false; party[1].alive = true; // teleporting
    party[2].name = "Mdps"; party[2].present = true; party[2].alive = false;
    fx::RollUpParty(f, party);
    CHECK(f.dead == 2 && f.alive == 1);
    CHECK((f.deadNames == std::vector<std::string>{"Mmage", "Mdps"}));
    CHECK((f.absentNames == std::vector<std::string>{"Mmage"}));
}

Run At(ai::DungeonPlan const* plan, std::size_t step)
{
    return Start(plan, step);
}

void TestObjectState()
{
    CHECK(fx::PlanObjectState(1) == 0);            // GO_STATE_READY: a closed door is the plan's `ready`
    CHECK(fx::PlanObjectState(0) == 1);            // GO_STATE_ACTIVE: an open door is the plan's `active`
    CHECK(fx::PlanObjectState(2) == 2);            // GO_STATE_DESTROYED: the door the cannon blew
    CHECK(fx::PlanObjectState(24) == 2);
}

void TestWaitObject(ai::DungeonPlan const* plan)
{
    World w;
    Run r = At(plan, kWaitDoor);
    Facts f;
    w.object.found = true;
    w.object.coreState = 1;
    w.object.readable = true;
    Read(f, w, r, 10, 0);
    CHECK(f.objectState == 0 && f.objectReadable);
    // the door opens: the plan's word 1 = the step's param, so the policy ends the step (after its own confirm time)
    w.object.coreState = 0;
    Facts g;
    Read(g, w, r, 10, 0);
    CHECK(g.objectState == 1 && g.objectState == int(plan->steps[kWaitDoor].param));
    // not found, readably: -1 and readable; not found, not readable: -1 and not readable (never "gone")
    w.object = fx::ObjectObs();
    w.object.readable = true;
    Facts h;
    Read(h, w, r, 10, 0);
    CHECK(h.objectState == -1 && h.objectReadable);
    w.object.readable = false;
    Facts i;
    Read(i, w, r, 10, 0);
    CHECK(i.objectState == -1 && !i.objectReadable);
    // the blast door: state 2
    Run blast = At(plan, kWaitBlast);
    w.object = fx::ObjectObs();
    w.object.found = true;
    w.object.coreState = 2;
    w.object.readable = true;
    Facts j;
    Read(j, w, blast, 22, 8);
    CHECK(j.objectState == 2 && j.objectState == int(plan->steps[kWaitBlast].param));
    // the policy ends the wait on the state it reads (the stale-confirm time is its own): drive the ticks and see the step advance
    Run drive = At(plan, kWaitDoor);
    w.object = fx::ObjectObs();
    w.object.found = true;
    w.object.coreState = 0;
    w.object.readable = true;
    for (int tick = 0; tick < 20 && drive.step == kWaitDoor; ++tick)
    {
        Facts k;
        Read(k, w, drive, 10, 0);
        (void)Tick(drive, k, kTickMs);
    }
    CHECK(drive.step != kWaitDoor);
    // a door that stays closed does not end the step
    Run closed = At(plan, kWaitDoor);
    w.object.coreState = 1;
    for (int tick = 0; tick < 10; ++tick)
    {
        Facts k;
        Read(k, w, closed, 10, 0);
        (void)Tick(closed, k, kTickMs);
    }
    CHECK(closed.step == kWaitDoor);
}

void TestWaitClear(ai::DungeonPlan const* plan)
{
    World w;
    Run r = At(plan, kWaitClear);
    w.hostiles = { fx::ClearObs{ 32, 0, 0, true }, fx::ClearObs{ 60, 0, 0, false } };      // one within the 15 yd radius of (30,0), one far
    Facts f;
    Read(f, w, r, 30, 0);
    CHECK(f.clearUnits.size() == 1 && f.clearUnits[0].engaged);
    CHECK(WaitClearCount(plan->steps[kWaitClear], f) == 1);
    // the policy waits while a hostile is there and ends the step when none is left
    Run drive = At(plan, kWaitClear);
    for (int tick = 0; tick < 6; ++tick)
    {
        Facts k;
        Read(k, w, drive, 30, 0);
        (void)Tick(drive, k, kTickMs);
    }
    CHECK(drive.step == kWaitClear);
    w.hostiles.clear();
    for (int tick = 0; tick < 10 && drive.step == kWaitClear; ++tick)
    {
        Facts k;
        Read(k, w, drive, 30, 0);
        CHECK(k.clearUnits.empty());
        (void)Tick(drive, k, kTickMs);
    }
    CHECK(drive.step != kWaitClear);
}

void TestOpenAndCarrier(ai::DungeonPlan const* plan)
{
    World w;
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2), Bag("Mdpsa", 3) };
    // an open with no item: the lead bot is the carrier and the order goes out to it
    Run r = At(plan, kOpenDoor);
    Facts f;
    Read(f, w, r, 10, 0);
    CHECK(f.carrier == "Mtank" && !f.carrierHasItem && !f.carrierBusy && f.taskReply == 0);
    std::string order = Tick(r, f, kTickMs);
    CHECK(order == "open " + EntryArg(17153, 10, 0, 0) + " Mtank");
    CHECK(r.orderSent);
    // the task answers ACK: the step ends
    w.view.taskCarrierKey = 1;
    w.view.reply = 1;
    w.view.replyText = "opened";
    Facts g;
    Read(g, w, r, 10, 0);
    CHECK(g.taskReply == 1 && g.taskText == "opened" && !g.carrierBusy);
    (void)Tick(r, g, kTickMs);
    CHECK(r.step == kWaitDoor);
    // a busy carrier is read (the policy waits for it)
    Run busy = At(plan, kOpenDoor);
    w.view.busyKeys = { 1 };
    w.view.taskCarrierKey = 0;
    w.view.reply = 0;
    Facts h;
    Read(h, w, busy, 10, 0);
    CHECK(h.carrierBusy);
    CHECK(Tick(busy, h, kTickMs).empty());
}

void TestItemCarrier(ai::DungeonPlan const* plan)
{
    // the cannon needs item 5397: the bot that holds it is the carrier, whoever it is
    World w;
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2, true), Bag("Mdpsa", 3) };
    Run r = At(plan, kOpenCannon);
    Facts f;
    Read(f, w, r, 20, 5);
    CHECK(f.carrier == "Mpriest" && f.carrierHasItem);
    std::string const order = Tick(r, f, kTickMs);
    CHECK(order == "open " + EntryArg(16398, 20, 5, 0) + " Mpriest");
    // the lead bot keeps it when it holds the item too
    w.view.bags = { Bag("Mtank", 1, true), Bag("Mpriest", 2, true) };
    Run lead = At(plan, kOpenCannon);
    Facts g;
    Read(g, w, lead, 20, 5);
    CHECK(g.carrier == "Mtank");
    // nobody holds it: the lead bot, no item: the policy pauses with the ask (it does not send an open it knows cannot work)
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2) };
    Run none = At(plan, kOpenCannon);
    Facts h;
    Read(h, w, none, 20, 5);
    CHECK(h.carrier == "Mtank" && !h.carrierHasItem);
    CHECK(Tick(none, h, kTickMs).empty() && none.state == State::Paused);
    // a dead bot that holds it is not the carrier; the split names who holds what
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2, true) };
    w.view.bags[1].fact.away = "dead";
    Run dead = At(plan, kOpenCannon);
    Facts i;
    Read(i, w, dead, 20, 5);
    CHECK(i.carrier == "Mtank" && !i.itemsSplit.empty() && i.itemsSplit.find("Mpriest") != std::string::npos);
    // an order out whose bot died is retired, and the step is read again from a fresh pick
    w.view.bags = { Bag("Mtank", 1, true), Bag("Mpriest", 2, true) };
    Run out = At(plan, kOpenCannon);
    out.orderSent = true;
    w.view.taskCarrierKey = 2;
    w.view.bags[1].fact.away = "dead";
    Facts j;
    Read(j, w, out, 20, 5);
    CHECK(w.retired == 1 && !out.orderSent);
    CHECK(j.carrier == "Mtank" && j.taskReply == 0);
    // a world that cannot read the bags leaves the facts at "nothing there"
    World blind;
    blind.bags = false;
    Run lost = At(plan, kOpenCannon);
    Facts k;
    Read(k, blind, lost, 20, 5);
    CHECK(k.carrier == "Mtank" && !k.carrierHasItem && k.taskReply == 0);
}

// #1035: an open_proof row's proof (the statue's light) is read into Facts, so the run's OpenProofStep can end the step. Before, no glue filled
// proofRead/proofUp: the proof never showed, the step paused after the use, and a resume (the statue already used) paused again.
void TestUseItemAt(ai::DungeonPlan plan)
{
    ai::PlanStep s;
    ai::ParsePlanStepRowKind("use_item_at", s.kind, s.exactLaunch, s.openProof);
    CHECK(s.kind == ai::PlanStepKind::UseItem && s.openProof && !s.exactLaunch);
    CHECK(std::string(ai::PlanStepRowKindName(s)) == "use_item_at");
    s.entry = 275989;
    s.flags = ai::kPlanFlagProofCreature;
    s.x = 223.378f;
    s.y = 173.78f;
    s.z = 57.971f;
    CHECK(ai::NormalizePlanStep(s) == ai::PlanStepRefusal::MissingEntry);
    s.entries = {247032};
    CHECK(ai::NormalizePlanStep(s) == ai::PlanStepRefusal::BadRadius);
    s.radius = 10;
    s.item = 1;
    CHECK(ai::NormalizePlanStep(s) == ai::PlanStepRefusal::BadParam);
    s.item = 0;
    CHECK(ai::NormalizePlanStep(s) == ai::PlanStepRefusal::None);
    plan.steps[kOpenProof] = s;
    World w;
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2) };
    w.view.bags[1].fact.held = {s.entry};
    w.view.bags[1].hasEntryItem = true;
    auto tick = [&](Run& run)
    {
        Facts facts;
        Read(facts, w, run, s.x, s.y);
        facts.leadZ = s.z;
        for (auto& m : facts.members)
            m.z = s.z;
        return Tick(run, facts, kTickMs);
    };
    Run unread = At(&plan, kOpenProof);
    CHECK(tick(unread).empty() && unread.state == State::Paused);
    w.proof.read = true;
    Run run = At(&plan, kOpenProof);
    CHECK(tick(run) == "use 275989 Mpriest");
    w.view.taskCarrierKey = 2;
    w.view.reply = 1;
    w.view.bags[1].fact.held.clear();
    w.view.bags[1].hasEntryItem = false;
    CHECK(tick(run).empty() && run.step == kOpenProof);
    // The only positive observation is inside combat, before the task can answer.
    Run killed = run;
    Facts combat;
    w.proof.up = true;
    Read(combat, w, killed, s.x, s.y);
    combat.leadZ = s.z;
    combat.anyInCombat = combat.leadInCombat = true;
    combat.carrierBusy = true;
    combat.taskReply = 0;
    Tick(killed, combat, kTickMs);
    CHECK(killed.step == kOpenProof);
    w.proof.up = false;
    w.proof.read = false;
    for (int i = 0; i < 40 && killed.step == kOpenProof && killed.state == State::Running; ++i)
        CHECK(tick(killed).find("use ") != 0);
    CHECK(killed.step == kAfterProof);
    w.proof.read = true;
    Run late = run;
    for (int i = 0; i < 15 && late.state == State::Running; ++i)
        CHECK(tick(late).empty());
    CHECK(late.state == State::Paused && late.step == kOpenProof);
    w.proof.up = true;
    CHECK(tick(run).empty() && run.step == kAfterProof);
    // A real resume resets the row, regroups and considers a walk back.
    // Neither a pause before dispatch nor one during the use spends a
    // second Tome when another player has since summoned Lyn.
    Run waiting = At(&plan, kOpenProof);
    w.proof.up = false;
    w.view.reply = 0;
    w.view.taskCarrierKey = 0;
    w.view.bags[1].fact.held = {s.entry};
    w.view.bags[1].hasEntryItem = true;
    CHECK(tick(waiting) == "use 275989 Mpriest");
    Pause(waiting, "operator");
    Run summoned = At(&plan, kOpenProof);
    w.proof.up = true;
    Pause(summoned, "operator");
    for (Run* paused : {&unread, &waiting, &late, &summoned})
    {
        CHECK(Resume(*paused));
        for (int j = 0; j < 40 && paused->step == kOpenProof; ++j)
        {
            std::string order = tick(*paused);
            CHECK(order.find("use ") != 0 && order.find("move ") != 0);
        }
        CHECK(paused->step == kAfterProof);
    }
}

void TestOpenProofFacts(ai::DungeonPlan const* plan)
{
    World w;
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2), Bag("Mdpsa", 3) };
    Run r = At(plan, kOpenProof);
    // read, not up yet: the order goes out to the lead bot
    w.proof.read = true;
    Facts f;
    Read(f, w, r, 40, 0);
    CHECK(f.proofRead && !f.proofUp);
    CHECK(Tick(r, f, kTickMs) == "open " + EntryArg(148830, 40, 0, 0) + " Mtank");
    // the task answers done and the light is up: the step ends
    w.view.taskCarrierKey = 1;
    w.view.reply = 1;
    w.view.replyText = "done";
    w.proof.up = true;
    Facts g;
    Read(g, w, r, 40, 0);
    CHECK(g.proofRead && g.proofUp && g.taskReply == 1);
    (void)Tick(r, g, kTickMs);
    CHECK(r.step == kAfterProof);
    // the same answer with the light never showing: the wait ends in a pause (the proof alone decides)
    Run late = At(plan, kOpenProof);
    w.proof.up = false;
    Facts h;
    Read(h, w, late, 40, 0);
    (void)Tick(late, h, kTickMs);
    for (int i = 0; i < 400 && late.step == kOpenProof && late.state == State::Running; ++i)
    {
        Facts t;
        Read(t, w, late, 40, 0);
        (void)Tick(late, t, kTickMs);
    }
    CHECK(late.step == kOpenProof && late.state != State::Running);
    // a resume after a use that took (the statue says "already open", the light is up): not used again, the step ends
    Run resumed = At(plan, kOpenProof);
    w.view.taskCarrierKey = 0;
    w.view.reply = 0;
    w.view.replyText.clear();
    w.proof.read = true;
    w.proof.up = true;
    Facts k;
    Read(k, w, resumed, 40, 0);
    CHECK(k.proofRead && k.proofUp);
    CHECK(Tick(resumed, k, kTickMs).empty());
    CHECK(resumed.step == kAfterProof);
    // an unreadable search (lead too far, grid not loaded) is never a proof and never a "gone"
    Run unread = At(plan, kOpenProof);
    w.proof = fx::ProofObs();
    Facts u;
    Read(u, w, unread, 40, 0);
    CHECK(!u.proofRead && !u.proofUp);
}

void TestLoot(ai::DungeonPlan const* plan)
{
    World w;
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2), Bag("Mdpsa", 3) };
    // a loot step: the order goes to the lead bot, by the entry at the plan's point (no remembered corpse)
    Run r = At(plan, kLootChest);
    Facts f;
    Read(f, w, r, 20, 0);
    CHECK(f.carrier == "Mtank" && !f.partyHasItem);
    std::string const order = Tick(r, f, kTickMs);
    CHECK(order == "loot " + EntryArg(17155, 20, 0, 0) + " Mtank 5397");
    // the item is already in a party bot's bags: the step ends without an order (a quest item of a member, or a loot already taken)
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2, true) };
    Run have = At(plan, kLootChest);
    Facts g;
    Read(g, w, have, 20, 0);
    CHECK(g.partyHasItem && g.itemHolder == "Mpriest");
    CHECK(Tick(have, g, kTickMs).empty() && have.step == kOpenCannon);
    // a refusal on the loot rules moves the order to the bot whose turn it is: facts say whose, after a refusal, from the remembered corpse
    w.view.bags = { Bag("Mtank", 1), Bag("Mpriest", 2), Bag("Mdpsa", 3) };
    Run refused = At(plan, kLootChest);
    CorpseMark mark;
    mark.guid = 99;
    refused.corpses[plan->steps[kLootChest].entry] = mark;
    refused.lootRefusal = std::string("failed: ") + tk::LootRightsText();
    refused.lootRights = true;
    w.view.corpse.checked = true;
    w.view.corpse.hasItem = true;
    w.view.corpse.turn = "Mpriest";
    Facts h;
    Read(h, w, refused, 20, 0);
    CHECK(h.corpseChecked && h.corpseHasItem && h.lootTurn == "Mpriest");
    // no refusal: the corpse is not read
    Run plain = At(plan, kLootChest);
    plain.corpses[plan->steps[kLootChest].entry] = mark;
    Facts i;
    Read(i, w, plain, 20, 0);
    CHECK(!i.corpseChecked && i.lootTurn.empty());
    // the loot method is the glue's own read (core half); ApplyConfig forces the FFA detour off on ForeverCore
    CHECK(!f.lootFfaOn);
    fx::Config ffa;
    ffa.lootFfa = true;
    Facts on;
    fx::ApplyConfig(on, ffa);
    CHECK(!on.lootFfaOn);
}

void TestUnreadSteps(ai::DungeonPlan const* plan)
{
    // a world with no answers for the new reads keeps the defaults and says what it did not know
    class Blind : public fx::StepWorld
    {
    public:
        std::set<std::string> notKnown;
        fx::PathObs PathFromLead(float, float, float) override { return fx::PathObs(); }
        bool LeadSees(float, float, float) override { return false; }
        std::vector<fx::CreatureObs> CreaturesOfEntry(std::uint32_t, float) override { return {}; }
        bool OwnBoss(ai::PlanStep const&, fx::OwnBossObs&) override { return false; }
        bool BossSpawns(ai::PlanStep const&, std::vector<fx::BossSpawnObs>&) override { return false; }
        void HopCandidates(float, float, float, float, std::vector<fx::HopObs>&) override {}
        bool GroundUnder(fx::CreatureObs const&, float, float&) override { return false; }
        void HostilesNear(float, std::vector<fx::ForwardObs>&) override {}
        void NotKnown(char const* field) override { notKnown.insert(field); }
    } blind;
    Run r = At(plan, kWaitDoor);
    Facts f;
    fx::LeadView lead;
    lead.x = 10; lead.y = 0; lead.alive = true; lead.mapId = 36; lead.name = "Mtank";
    DungeonRun::MoveProbeCache probe;
    fx::ReadStepFacts(f, r, lead, probe, blind);
    CHECK(f.objectState == -1 && !f.objectReadable && blind.notKnown.count("objectState"));
    Run c = At(plan, kWaitClear);
    Facts g;
    fx::ReadStepFacts(g, c, lead, probe, blind);
    CHECK(g.clearUnits.empty() && blind.notKnown.count("clearUnits"));
    Run o = At(plan, kOpenCannon);
    Facts h;
    fx::ReadStepFacts(h, o, lead, probe, blind);
    CHECK(h.carrier.empty() && !h.carrierHasItem && blind.notKnown.count("carrier"));
}
}

// The door of a gossip row (its `door` object beside the NPC) and an open row's own object are read every tick, so the
// policy can end the step on a door that already reads open; neither was read before.
void TestDoorFacts()
{
    auto table = std::make_shared<ai::DungeonPlanTable>();
    CHECK(table->AddPlan("doors", 33));
    PlanStep talk;
    talk.leg = 0;
    talk.seq = 0;
    talk.kind = ai::PlanStepKind::Gossip;
    talk.entry = 3849;
    talk.param = 1;
    talk.door = 18895;
    talk.x = 10;
    CHECK(table->AddStep("doors", talk) == ai::PlanStepRefusal::None);
    PlanStep open;
    open.leg = 0;
    open.seq = 1;
    open.kind = ai::PlanStepKind::Open;
    open.entry = 18895;
    open.x = 10;
    CHECK(table->AddStep("doors", open) == ai::PlanStepRefusal::None);
    table->Seal();
    ai::DungeonPlan const* plan = table->Find("doors");
    CHECK(plan != nullptr);

    World w;
    w.object.found = true;
    w.object.door = true;
    w.object.coreState = 0; // GO_STATE_ACTIVE: an open door is the plan's state 1
    w.object.readable = true;
    {
        Run r = Start(plan, 0);
        Facts f;
        Read(f, w, r, 10, 0);
        CHECK(f.objectState == 1 && f.objectReadable && f.objectIsDoor);
    }
    {
        Run r = Start(plan, 1);
        Facts f;
        Read(f, w, r, 10, 0);
        CHECK(f.objectState == 1 && f.objectReadable && f.objectIsDoor);
    }
    w.object.coreState = 1; // GO_STATE_READY: a closed door
    {
        Run r = Start(plan, 0);
        Facts f;
        Read(f, w, r, 10, 0);
        CHECK(f.objectState == 0 && f.objectReadable && f.objectIsDoor);
    }
    // A lever, goober or chest reads active for its own reasons: the same state 1 is not a door standing open.
    w.object.coreState = 0;
    w.object.door = false;
    {
        Run r = Start(plan, 0);
        Facts f;
        Read(f, w, r, 10, 0);
        CHECK(f.objectState == 1 && f.objectReadable && !f.objectIsDoor);
    }
}

void TestRitualFacts()
{
    class RitualWorld : public World
    {
    public:
        long long event = 0;
        std::uint32_t requested = 0;
        bool InstanceData(std::uint32_t id, long long& out) override
        {
            requested = id;
            out = event;
            return true;
        }
    };
    for (std::uint32_t id : {1u, 2u})
    {
        ai::DungeonPlan plan;
        plan.map = 70;
        PlanStep start;
        start.kind = ai::PlanStepKind::Ritual;
        start.entry = id == 1 ? 130511 : 133234;
        start.param = 3;
        PlanStep hold;
        hold.kind = ai::PlanStepKind::Hold;
        hold.entry = id;
        hold.param = 3;
        hold.flags = ai::kPlanFlagDoneData | ai::kPlanFlagEncounter;
        plan.steps = {start, hold};
        Run r = Start(&plan, 0);
        RitualWorld w;
        w.view.reply = 1; // stale reply from an earlier task must not advance
        Facts before;
        Read(before, w, r, 0, 0);
        CHECK(before.carrier == "Mtank" && before.taskReply == 0 && before.eventData == 0);
        CHECK(w.requested == id && !w.notKnown.count("stepKind"));
        r.orderSent = true;
        w.view.reply = 0;
        w.view.busyKeys = {1, 2, 3};
        Facts busy;
        Read(busy, w, r, 0, 0);
        CHECK(busy.carrierBusy && busy.taskReply == 0);
        w.view.busyKeys.clear();
        w.view.reply = 1;
        w.view.replyText = "instance event started";
        w.event = 1;
        Facts done;
        Read(done, w, r, 0, 0);
        CHECK(!done.carrierBusy && done.taskReply == 1 && done.eventData == 1);
        std::string order;
        RitualStep(r, done, plan.steps[0], kTickMs, order);
        CHECK(r.step == 1 && order.empty()); // next is the hold, not dungeon completion
        Run alreadyDone = Start(&plan, 0);
        w.event = 3;
        Facts skipped;
        Read(skipped, w, alreadyDone, 0, 0);
        RitualStep(alreadyDone, skipped, plan.steps[0], kTickMs, order);
        CHECK(alreadyDone.step == 1 && order.empty());
    }
}


void TestDataHoldReadsCombatUnits()
{
    class HoldWorld : public World
    {
    public:
        bool done = false;
        bool BlackmawSpiritDone() override { return done; }
        long long data = 1;
        int scans = 0;
        std::vector<fx::CreatureObs> creatures;
        bool InstanceData(std::uint32_t, long long& value) override { value = data; return true; }
        std::vector<fx::CreatureObs> CreaturesOfEntry(std::uint32_t entry, float) override
        {
            ++scans;
            std::vector<fx::CreatureObs> result;
            for (auto const& c : creatures) if (c.entry == entry) result.push_back(c);
            return result;
        }
    };
    {
        ai::DungeonPlan plan;
        plan.map = 2974;
        PlanStep hold;
        hold.kind = ai::PlanStepKind::Hold;
        hold.entry = 247231;
        hold.param = 1247237;
        hold.flags = ai::kPlanFlagDoneAttackable;
        hold.entries = {249064, 249061, 249065};
        hold.radius = 55;
        hold.timeoutS = 180;
        CHECK(ai::NormalizePlanStep(hold) == ai::PlanStepRefusal::None);
        auto invalid = hold;
        invalid.entries.push_back(hold.entry);
        CHECK(ai::NormalizePlanStep(invalid) == ai::PlanStepRefusal::BadParam);
        invalid = hold;
        invalid.flags |= ai::kPlanFlagDoneData;
        CHECK(ai::NormalizePlanStep(invalid) == ai::PlanStepRefusal::BadParam);
        PlanStep boss;
        boss.kind = ai::PlanStepKind::Boss;
        boss.entry = hold.entry;
        plan.steps = {hold, boss};
        Run r = Start(&plan, 0);
        HoldWorld w;
        fx::CreatureObs target;
        target.entry = hold.entry;
        target.handle = 73;
        target.hostile = true;
        target.x = target.distLead = 45;
        auto tick = [&]()
        {
            Facts f;
            Read(f, w, r, 0, 0);
            return Tick(r, f);
        };
        for (auto id : hold.entries)
        {
            fx::CreatureObs wave = target;
            wave.entry = id;
            wave.handle = id;
            wave.x = wave.distLead = 8;
            w.creatures = {target, wave};
            Facts f;
            Read(f, w, r, 0, 0);
            CHECK(f.units.size() == 1 && f.units.front().entry == id && f.eventData != 1);
            tick();
            w.creatures.clear();
            for (int j = 0; j < 8; ++j) tick();
            CHECK(r.step == 0 && r.state == State::Running);
        }
        target.protectionCleared = true;
        for (int j = 0; j < 6; ++j)
        {
            auto bad = target;
            if (j == 0) bad.alive = false;
            if (j == 1) bad.attackable = false;
            if (j == 2) bad.selectable = false;
            if (j == 3) bad.x = 56;
            if (j == 4) bad.evading = true;
            if (j == 5) bad.hostile = false;
            w.creatures = {bad};
            tick();
            CHECK(r.step == 0);
        }
        // A despawn alone is never a kill. The script can prove completion after the corpse is gone.
        w.creatures.clear();
        w.done = true;
        Run cleared = Start(&plan, 0);
        Facts proof;
        Read(proof, w, cleared, 0, 0);
        CHECK(proof.eventData == 3);
        Tick(cleared, proof);
        CHECK(cleared.step == 1);
        Run next = Start(&plan, 1);
        Facts after;
        Read(after, w, next, 0, 0);
        CHECK(after.bossOwnDead && after.bossOwnDeadEntry == 247231);
        plan.map = 2959;
        Facts foreign;
        Read(foreign, w, r, 0, 0);
        CHECK(foreign.eventData != 3);
        plan.map = 2974;
        w.done = false;
        Pause(r, "between waves");
        CHECK(Resume(r));
        w.creatures = {target};
        for (int j = 0; j < 15 && r.step == 0; ++j) tick();
        CHECK(r.step == 1 && r.state == State::Running);
    }
    for (auto entry : {4857u, 2748u})
    {
        ai::DungeonPlan plan;
        plan.name = "uldaman";
        plan.map = 70;
        PlanStep hold;
        hold.kind = ai::PlanStepKind::Hold;
        hold.entry = entry == 4857 ? 1 : 2;
        hold.param = 3;
        hold.flags = ai::kPlanFlagDoneData | ai::kPlanFlagEncounter;
        hold.radius = 30;
        hold.timeoutS = 600;
        hold.entries = {entry};
        CHECK(ai::NormalizePlanStep(hold) == ai::PlanStepRefusal::None);
        plan.steps = {hold};
        Run r = Start(&plan, 0);
        HoldWorld w;
        fx::CreatureObs awake;
        awake.handle = 701;
        awake.entry = entry;
        awake.x = awake.distLead = 17;
        awake.engaged = true;
        // Pet-tanked / not yet hitting a party player: no partyAttackers fallback.
        w.creatures = {awake};
        Facts f;
        Read(f, w, r, 0, 0);
        f.leadIsTank = f.leadStaying = f.anyInCombat = true;
        f.carrier = "Mtank";
        CHECK(f.eventData == 1);
        CHECK(w.scans == 1 && f.holdUnitsRead && f.units.size() == 1);
        // Combat starts on entry to the hold, before its non-combat HoldStep ever ran.
        std::string order = Tick(r, f);
        CHECK(r.eventOn);
        CHECK(order == "attack 701 Mtank");
        CHECK(r.holdUnstayed);

        // Once the attack has released stay and the tank owns it, do not resend.
        f.leadStaying = false;
        if (!f.units.empty()) f.units[0].victimLead = true;
        CHECK(Tick(r, f).empty());
        // An unread/far event is no authority to release a tank from stay.
        Run unread = Start(&plan, 0);
        Facts far;
        Read(far, w, unread, 200, 0);
        far.leadIsTank = far.leadStaying = far.anyInCombat = true;
        far.carrier = "Mtank";
        CHECK(!far.holdUnitsRead && far.units.empty());
        CHECK(Tick(unread, far).empty() && !unread.eventOn);

        // Dormant statues remain visible facts but never become attack orders.
        w.creatures[0].engaged = false;
        w.creatures[0].attackable = false;
        Run dormant = Start(&plan, 0);
        dormant.eventOn = true;
        Facts g;
        Read(g, w, dormant, 0, 0);
        g.leadIsTank = g.leadStaying = g.anyInCombat = true;
        g.carrier = "Mtank";
        order.clear();
        CheckGuard(dormant, g, kTickMs, order);
        CHECK(order.empty());

        // Dead/absent units cannot complete an instance-data hold prematurely.
        w.creatures.clear();
        Facts waiting;
        Read(waiting, w, dormant, 0, 0);
        order.clear();
        HoldStep(dormant, waiting, hold, kTickMs, order);
        CHECK(dormant.step == 0);
        w.data = 3;
        Facts done;
        Read(done, w, dormant, 0, 0);
        HoldStep(dormant, done, hold, kTickMs, order);
        CHECK(dormant.step == 1);
    }
}

// #1107 (GitLab #50): a reloaded Sunken Temple instance restores the Secret Circle's DONE state but spawns no small light, so the done circle
// stands in for the light. While the circle is in progress (or unknown, or on another map) the local light read stays the proof.
void TestProofDoneByInstance()
{
    CHECK(fx::ProofDoneByInstance(109, 148883, true, 3));
    CHECK(!fx::ProofDoneByInstance(109, 148883, true, 1));    // the circle in progress: the small light is the proof
    CHECK(!fx::ProofDoneByInstance(109, 148883, true, 0));
    CHECK(!fx::ProofDoneByInstance(109, 148883, false, 3));   // no instance script: not a proof
    CHECK(!fx::ProofDoneByInstance(109, 148937, true, 3));    // the big light's entry is never a statue row's proof
    CHECK(!fx::ProofDoneByInstance(90, 148883, true, 3));     // another map
}

int main()
{
    TestProofDoneByInstance();
    TestDataHoldReadsCombatUnits();
    TestRitualFacts();
    auto table = MakePlan();
    ai::DungeonPlan const* plan = table->Find("s9test");
    if (!plan || plan->steps.size() != kSteps)
    {
        std::printf("plan not built (%zu steps)\n", plan ? plan->steps.size() : 0);
        return 2;
    }
    TestObjectState();
    TestAbsentMember();
    TestWaitObject(plan);
    TestWaitClear(plan);
    TestOpenAndCarrier(plan);
    TestItemCarrier(plan);
    TestLoot(plan);
    TestOpenProofFacts(plan);
    TestUseItemAt(*plan);
    TestUnreadSteps(plan);
    TestDoorFacts();
    std::printf("test_run_facts_s9: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
