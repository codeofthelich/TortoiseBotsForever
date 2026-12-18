// Standalone test of the PURE half of the run order executor (forever/src/host/run/TbRunOrdersPure.h; package O6, forever/docs/RUN-S6-O-NOTES.md):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_run_orders.cpp -o /tmp/test_run_orders && /tmp/test_run_orders
// It runs next to the run leader's own header (runtime/DungeonRunPolicy.h) so that every refusal text is checked against the policy's parsers.
#include "forever/src/host/run/TbRunOrdersPure.h"
#include "runtime/DungeonRunPolicy.h"

#include <cstdio>
#include <map>

namespace od = TortoiseBots::run::orders;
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

static std::string CodeOf(std::string const& order)
{
    od::Parsed p;
    std::string code, message;
    od::ParseOrder(order, p, code, message);
    return code;
}

static void TestParse()
{
    // The strings the policy builds (DungeonRunPolicy.h: MoveOrder 3408, WalkOrder 3415, pull/pullback 11716, attack 10309, focus 10652, rest 22903, revive 22084).
    od::Parsed p = Parse(DR::MoveOrder(-405.3f, 12.5f, -19.9f, false));
    CHECK(p.verb == od::Verb::Move && !p.direct && std::fabs(p.x + 405.3f) < 0.06f && std::fabs(p.y - 12.5f) < 0.06f && std::fabs(p.z + 19.9f) < 0.06f);
    p = Parse(DR::MoveOrder(1.0f, 2.0f, 3.0f, true));
    CHECK(p.verb == od::Verb::Move && p.direct);
    p = Parse(DR::WalkOrder("Mdpsa", 4.0f, 5.0f, 6.0f));
    CHECK(p.verb == od::Verb::Walk && p.bot == "Mdpsa" && p.z == 6.0f);
    CHECK(p.stayRangeYd == 0.0f);
    // The fight-back stand return and retreat carry a stay range (DR::WithStayRange): parsed off the end, the point unchanged.
    p = Parse(DR::WithStayRange(DR::MoveOrder(393.3f, 320.0f, 9.9f, false), 1.09f));
    CHECK(p.verb == od::Verb::Move && !p.direct && std::fabs(p.x - 393.3f) < 0.06f && std::fabs(p.z - 9.9f) < 0.06f &&
        std::fabs(p.stayRangeYd - 1.09f) < 0.001f);
    p = Parse(DR::WithStayRange(DR::WalkOrder("Prist", 393.3f, 324.0f, 8.2f), 1.09f));
    CHECK(p.verb == od::Verb::Walk && p.bot == "Prist" && std::fabs(p.y - 324.0f) < 0.06f && std::fabs(p.stayRangeYd - 1.09f) < 0.001f);
    CHECK(DR::WithStayRange(DR::MoveOrder(1.0f, 2.0f, 3.0f, true), 1.0f) == DR::MoveOrder(1.0f, 2.0f, 3.0f, true)); // a direct move takes none
    CHECK(DR::WithStayRange(DR::WalkOrder("A", 1.0f, 2.0f, 3.0f), 0.0f) == DR::WalkOrder("A", 1.0f, 2.0f, 3.0f));
    CHECK(DR::WithoutStayRange(DR::WithStayRange(DR::MoveOrder(1.0f, 2.0f, 3.0f, false), 1.0f)) == DR::MoveOrder(1.0f, 2.0f, 3.0f, false));
    Parse("move 1.0 2.0 3.0 range 0", false);
    Parse("move 1.0 2.0 3.0 range x", false);
    Parse("move 1.0 2.0 3.0 direct range 1.0", false);
    Parse("walk Prist 1.0 2.0 3.0 range -1", false);
    p = Parse("pull 12 body");
    CHECK(p.verb == od::Verb::Pull && p.handle == 12 && p.body);
    p = Parse("pull 12");
    CHECK(p.verb == od::Verb::Pull && p.handle == 12 && !p.body);
    p = Parse("pullback 4096");
    CHECK(p.verb == od::Verb::Pullback && p.handle == 4096);
    p = Parse("attack 7 Mpriest");
    CHECK(p.verb == od::Verb::Attack && p.handle == 7 && p.bot == "Mpriest");
    p = Parse("attack 7");
    CHECK(p.verb == od::Verb::Attack && p.bot.empty());
    p = Parse("focus 9");
    CHECK(p.verb == od::Verb::Focus && p.handle == 9);
    CHECK(Parse("portal").verb == od::Verb::Portal);
    CHECK(Parse("portal-gather").verb == od::Verb::Portal && Parse("portal-gather").word == "portal-gather");
    CHECK(CodeOf("portal-gather 656243") == "invalid");
    CHECK(CodeOf("portal 656243") == "invalid");
    CHECK(Parse("rest").verb == od::Verb::Rest);
    CHECK(Parse("REST").verb == od::Verb::Rest);
    CHECK(Parse("revive party").verb == od::Verb::ReviveParty);
    CHECK(Parse("stay").verb == od::Verb::Stay);
    CHECK(Parse("follow").verb == od::Verb::Follow);
    p = Parse("summon Mdpsb");
    CHECK(p.verb == od::Verb::Summon && p.bot == "Mdpsb");

    // G8: the run's crowd-control orders (DungeonRunPolicy.h: CcOrderText, CcClearOrder) are carried out (they were `unsupported` before).
    p = Parse("cc moon 77 Mmage");
    CHECK(p.verb == od::Verb::Cc && p.mark == "moon" && p.handle == 77 && p.bot == "Mmage" && p.family.empty());
    p = Parse("cc square 12 Mmage polymorph");
    CHECK(p.verb == od::Verb::Cc && p.family == "polymorph");
    p = Parse("CC Moon 5 Mmage Shackle Undead", false);       // two words after the bot: more than the grammar's four arguments
    p = Parse("cc moon 5 Mmage shackleundead");
    CHECK(p.verb == od::Verb::Cc && p.family == "shackleundead");
    p = Parse("cc clear Mmage");
    CHECK(p.verb == od::Verb::CcClear && p.bot == "Mmage" && p.mark.empty());
    // M4 (tactical orders, D13): `cc <mark> <guid>` is the party pick (no bot named); the third word is the family when it is one, else a bot.
    p = Parse("cc moon 77");
    CHECK(p.verb == od::Verb::Cc && p.mark == "moon" && p.handle == 77 && p.bot.empty() && p.family.empty());
    p = Parse("cc moon 77 polymorph");
    CHECK(p.verb == od::Verb::Cc && p.bot.empty() && p.family == "polymorph");
    p = Parse("cc moon 77 Shackleundead");
    CHECK(p.verb == od::Verb::Cc && p.bot.empty() && p.family == "shackleundead");
    p = Parse("cc moon 77 Mmage polymorph");
    CHECK(p.verb == od::Verb::Cc && p.bot == "Mmage" && p.family == "polymorph");
    // `none` is not a family in the 3-word form: it names a bot. A bot called like a family uses the 4-word form with `none`.
    p = Parse("cc moon 77 none");
    CHECK(p.verb == od::Verb::Cc && p.bot == "none" && p.family.empty());
    p = Parse("cc moon 77 Sap none");
    CHECK(p.verb == od::Verb::Cc && p.bot == "Sap" && p.family == "none");
    // The commander's unit word is the 32-hex guid text `.tb state` prints: the handle stays 0 and the token goes to the executor (as pull and attack).
    p = Parse("cc moon 0000000000000000F130000100000042");
    CHECK(p.verb == od::Verb::Cc && p.handle == 0 && p.targetToken == "0000000000000000F130000100000042" && p.bot.empty());
    p = Parse("cc moon 0000000000000000F130000100000042 Mmage");
    CHECK(p.verb == od::Verb::Cc && p.handle == 0 && p.bot == "Mmage");
    p = Parse("cc clear Mmage moon 0000000000000000F130000100000042");
    CHECK(p.verb == od::Verb::CcClear && p.handle == 0 && p.targetToken.size() == 32 && p.bot == "Mmage" && p.mark == "moon");
    p = Parse("cc clear");
    CHECK(p.verb == od::Verb::CcClear && p.bot.empty() && p.mark.empty());
    p = Parse("cc moon 5 Mmage fear");
    CHECK(p.verb == od::Verb::Cc && p.bot == "Mmage" && p.family == "fear");
    p = Parse("cc clear Mmage moon 77");
    CHECK(p.verb == od::Verb::CcClear && p.bot == "Mmage" && p.mark == "moon" && p.handle == 77);
    {
        // the strings the policy builds parse back to what it meant
        DR::CcPick pick;
        pick.mark = "moon";
        pick.bot = "Mmage";
        p = Parse(DR::CcOrderText(pick, 4242));
        CHECK(p.verb == od::Verb::Cc && p.handle == 4242 && p.bot == "Mmage" && p.mark == "moon");
        DR::Run::CcHold hold;
        hold.bot = "Mmage";
        hold.mark = "moon";
        p = Parse(DR::CcClearOrder(hold, 4242));
        CHECK(p.verb == od::Verb::CcClear && p.handle == 4242 && p.mark == "moon" && p.bot == "Mmage");
    }
    for (char const* bad : { "cc", "cc moon", "cc blue 5", "cc blue 5 Mmage", "cc moon 0", "cc skull x", "cc moon 0 Mmage", "cc moon 5 Mmage dance", "cc moon 5 Mmage fear extra", "cc clear Mmage moon", "cc clear Mmage blue 5" })
    {
        Parse(bad, false);
        CHECK(CodeOf(bad) == "invalid");
    }
    // the host's refusal words map to the order answer's
    CHECK(od::CcAnswerCode("target-dead") == "invalid-target" && od::CcAnswerCode("not-attackable") == "invalid-target");
    CHECK(od::CcAnswerCode("bad-mark") == "invalid" && od::CcAnswerCode("no-party") == "not-bound");
    CHECK(od::CcAnswerCode("no-engine") == "no-engine" && od::CcAnswerCode("failed") == "failed" && od::CcAnswerCode("anything") == "failed");

    // The stranded lead bot's own teleport (DungeonRunPolicy.h StrandedTeleportTick: "rescue from ... to ..."): carried out by the
    // executor (TbRunOrders.cpp DoRescue), so it parses; a broken one is `invalid`.
    p = Parse("rescue from -445.0 101.0 -190.0 to -422.4 82.4 -172.9");
    CHECK(p.verb == od::Verb::Rescue && std::fabs(p.fromX + 445.0f) < 0.1f && std::fabs(p.x + 422.4f) < 0.1f);
    CHECK(CodeOf("rescue from a to 1 2 3") == "invalid");
    CHECK(CodeOf("rescue -445.0 101.0 -190.0 to -422.4 82.4 -172.9") == "invalid");
    // The approach skip's teleport carries a trailing `skip` (its landing is judged by the executor); the plain one does not.
    p = Parse("rescue from -445.0 101.0 -190.0 to -422.4 82.4 -172.9 skip");
    CHECK(p.verb == od::Verb::Rescue && p.skip && std::fabs(p.x + 422.4f) < 0.1f);
    CHECK(!Parse("rescue from -445.0 101.0 -190.0 to -422.4 82.4 -172.9").skip);
    CHECK(CodeOf("rescue from -445.0 101.0 -190.0 to -422.4 82.4 -172.9 walk") == "invalid");
    // A member's teleport of an approach skip names its bot before "from" (the lead bot's has no name).
    p = Parse("rescue Ann from -445.0 101.0 -190.0 to -422.4 82.4 -172.9 skip");
    CHECK(p.verb == od::Verb::Rescue && p.bot == "Ann" && p.skip && std::fabs(p.x + 422.4f) < 0.1f);
    p = Parse("rescue Ann from -445.0 101.0 -190.0 to -422.4 82.4 -172.9");
    CHECK(p.verb == od::Verb::Rescue && p.bot == "Ann" && !p.skip);
    CHECK(Parse("rescue from -445.0 101.0 -190.0 to -422.4 82.4 -172.9").bot.empty());
    CHECK(CodeOf("rescue Ann from -445.0 101.0 -190.0 to -422.4 82.4 -172.9 walk") == "invalid");
    CHECK(CodeOf("rescue Ann -445.0 101.0 -190.0 to -422.4 82.4 -172.9") == "invalid");
    // The route return's own teleport (DungeonRunPolicy.h RouteReturnTick: "bring <bot>"): a host bot brought to the lead
    // bot by the executor (TbRunOrders.cpp DoBring); a broken one is `invalid`.
    p = Parse("bring Mheal");
    CHECK(p.verb == od::Verb::Bring && p.bot == "Mheal");
    CHECK(CodeOf("bring") == "invalid");
    CHECK(CodeOf("bring Mheal Mheal") == "invalid");
    p = Parse("ritual entry:130511@104.8,272.5,-26.5 Abtank Abhunt Abrogue");
    CHECK(p.verb == od::Verb::Ritual && p.ritual.bots.size() == 3 && p.ritual.spec.entry == 130511);
    CHECK(CodeOf("ritual 5 A a") == "invalid");
    CHECK(CodeOf("ritual 5 A") == "invalid");
    CHECK(CodeOf("ritual bad-target A B") == "invalid");
    // Refused by grammar: the verbs the module does not carry out are `unsupported`, a broken one `invalid`.
    for (char const* order : { "escape from 1 2 3 4 5 6", "fetch 1 2 3", "return Mdps 389", "rejoin Mdps",
             "state 5", "enter near" })
    {
        Parse(order, false);
        CHECK(CodeOf(order) == "unsupported");
    }
    for (char const* order : { "", "dance", "move 1 2", "move 1 2 3 sideways", "move nan 2 3", "walk Mdps 1 2", "pull", "pull abc", "attack", "attack 0", "focus", "focus 1 2", "rest now", "revive Mdps" })
    {
        Parse(order, false);
        std::string const code = CodeOf(order);
        CHECK(code == "invalid" || code == "unsupported");
    }
    // S9 (O9): loot, lootmethod, open and use have a grammar now (the executor judges them: forever/tools/test_run_tasks.cpp); a broken one is `invalid`.
    CHECK(Parse("loot 5 Mdps").verb == od::Verb::Loot);
    CHECK(Parse("lootmethod ffa").verb == od::Verb::LootMethod);
    CHECK(Parse("open entry:1 Mdps").verb == od::Verb::Open);
    CHECK(Parse("use 5 Mdps").verb == od::Verb::Use);
    // WC: the plan's own gossip step has a grammar (`gossip <entry> <bot> <option>`, GossipOrder); the executor judges the menu (test_run_tasks).
    CHECK(Parse("gossip 3678 Mtank 1").verb == od::Verb::Gossip);
    CHECK(Parse("gossip 3678 Mtank 1").bot == "Mtank");
    CHECK(Parse("gossip 3678 Mtank 1").task.gossip.index == 1 && Parse("gossip 3678 Mtank 1").task.gossip.entry == 3678);
    CHECK(Parse("gossip 3678 Mtank \"Let the event begin!\"").task.gossip.text == "Let the event begin!");
    for (char const* order : { "loot", "loot 5", "lootmethod", "lootmethod sideways", "open", "open entry:0 Mdps", "use", "use 5" })
    {
        Parse(order, false);
        CHECK(CodeOf(order) == "invalid");
    }
    // M2: the Turtle command's pull options are carried out, in the canonical text the h3 order takes.
    p = Parse("pull 12 5 ranged");
    CHECK(p.verb == od::Verb::Pull && p.handle == 12 && p.pullOption == "5 ranged" && !p.body);
    p = Parse("pull 12 ranged 5");
    CHECK(p.verb == od::Verb::Pull && p.pullOption == "5 ranged");
    p = Parse("pull 12 body");
    CHECK(p.verb == od::Verb::Pull && p.pullOption == "body" && p.body);
    p = Parse("pull 12");
    CHECK(p.verb == od::Verb::Pull && p.pullOption.empty());
    p = Parse("pullback 12 5");
    CHECK(p.verb == od::Verb::Pullback && p.pullOption == "5");
    Parse("pull 12 ranged body", false);
    CHECK(CodeOf("pull 12 ranged body") == "invalid");
    Parse("pullback 12 61", false);
    CHECK(CodeOf("pullback 12 61") == "invalid");
    Parse("pull 12 5 body extra", false);
}

// The refusal texts against the run leader's own parsers (the whole point of "the answer is in the Turtle shape").
static void TestTexts()
{
    RC::MoveFacts f;
    f.maxDistance = 150.0f;
    f.distanceFromLead = 40.0f;
    f.pathType = 0x0001;

    // ok: a complete path that ends on the point
    CHECK(od::JudgeMove(f).ok);

    // too far
    f.distanceFromLead = 200.0f;
    od::Judged j = od::JudgeMove(f);
    CHECK(!j.ok && j.code == "too-far");
    CHECK(DR::ReactTooFarAnswer(j.text));
    CHECK(!DR::UnreachableAnswer(j.text));
    CHECK(DR::DirectStragglerName(j.text).empty());      // a plain too-far is not a direct step's straggler

    // review fix 6: the glue answers a too-far point from the distance alone, before it reads a path: so the verdict must not depend on any path fact
    // (CheckLeadMove returns early on CheckMove == TooFar with pathType 0 and no end facts; the judge must then say the same as with the real ones).
    for (unsigned type : {0u, 0x0001u, 0x0004u, 0x0008u, 0x0010u})
        for (float endOffset : {0.0f, 12.0f})
        {
            RC::MoveFacts far;
            far.maxDistance = 150.0f;
            far.distanceFromLead = 20000.0f;
            far.pathType = type;
            far.endOffset = endOffset;
            far.endFromLead = 0.5f;
            RC::MoveFacts bare = far;
            bare.pathType = 0;
            bare.endOffset = 0.0f;
            bare.endFromLead = -1.0f;
            CHECK(RC::CheckMove(far) == RC::MoveVerdict::TooFar);
            CHECK(RC::CheckMove(bare) == RC::MoveVerdict::TooFar);
            CHECK(od::JudgeMove(far).code == od::JudgeMove(bare).code && od::JudgeMove(far).text == od::JudgeMove(bare).text);
        }
    RC::MoveFacts none;
    none.distanceFromLead = 1.0f;       // no ReactDistance configured: always too far (the early return takes this too)
    none.maxDistance = 0.0f;
    CHECK(RC::CheckMove(none) == RC::MoveVerdict::TooFar);

    // no path, and a path that goes nowhere from the lead's own spot
    f.distanceFromLead = 40.0f;
    f.pathType = 0x0008;
    j = od::JudgeMove(f);
    CHECK(!j.ok && j.code == "unreachable" && DR::UnreachableAnswer(j.text) && DR::IsPathRefusal(j.text) && !DR::LeadNoProgressRefusal(j.text));
    f.pathType = 0x0004;
    f.endFromLead = 0.5f;
    j = od::JudgeMove(f);
    CHECK(!j.ok && j.code == "unreachable" && DR::LeadNoProgressRefusal(j.text) && DR::UnreachableAnswer(j.text));
    // a complete path that ends far from the point
    f.pathType = 0x0001;
    f.endFromLead = 30.0f;
    f.endOffset = 12.0f;
    j = od::JudgeMove(f);
    CHECK(!j.ok && j.code == "off-mesh" && DR::UnreachableAnswer(j.text) && DR::IsPathRefusal(j.text));
    // hold here (within a yard) is ok whatever the path says
    f.distanceFromLead = 0.5f;
    f.pathType = 0x0008;
    CHECK(od::JudgeMove(f).ok);
    // a gather onto the lead's own spot within 3 yd
    f.distanceFromLead = 2.5f;
    f.leadSpotGather = true;
    f.fromRunLeader = true;
    CHECK(od::JudgeMove(f).ok);
    f.leadSpotGather = false;
    CHECK(!od::JudgeMove(f).ok);

    // direct steps (#718): the lead's own checks, then each follower's join onto the lead bot's line
    std::vector<od::DirectFollower> party;
    od::DirectFollower a;
    a.name = "Mpriest";
    a.horizontalToLead = 30.0f;      // a 30 yd navmesh path to the lead bot's spot
    a.pathComplete = true;
    a.pathLength = 30.0f;
    party.push_back(a);
    CHECK(od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, true, party).ok);
    j = od::JudgeDirect("Mtank", 40.0f, 1.0f, true, 20.0f, 20.0f, true, party);
    CHECK(!j.ok && j.code == "too-far" && !DR::ReactTooFarAnswer(j.text));
    j = od::JudgeDirect("Mtank", 10.0f, 1.0f, false, 0.0f, 20.0f, true, party);
    CHECK(!j.ok && j.code == "no-ground");
    j = od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, false, party);
    CHECK(!j.ok && j.code == "no-los");
    // The far follower takes the lead bot's line: to its spot on the navmesh, then across the hole.
    RC::DirectJoin const farJoin = RC::ChooseDirectJoin(a.horizontalToLead, a.verticalToLead, a.seesLead, a.pathComplete, a.pathLength, a.ownLine);
    CHECK(farJoin == RC::DirectJoin::Path);
    od::DirectWalk farWalk = od::FollowerWalk(farJoin, 1.0f, 2.0f, 3.0f, 5.0f, 6.0f, 4.0f);
    CHECK(farWalk.ok && farWalk.launch && farWalk.launchX == 1.0f && farWalk.launchY == 2.0f && farWalk.launchZ == 3.0f);
    CHECK(farWalk.x == 5.0f && farWalk.y == 6.0f && farWalk.z == 4.0f);
    // One without a path that stands beside the lead bot on its floor in its sight: straight to its spot, then the line.
    od::DirectFollower beside;
    beside.name = "Mdps";
    beside.horizontalToLead = 4.0f;
    beside.verticalToLead = 0.5f;
    beside.seesLead = true;
    party.push_back(beside);
    CHECK(od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, true, party).ok);
    RC::DirectJoin const besideJoin = RC::ChooseDirectJoin(beside.horizontalToLead, beside.verticalToLead, beside.seesLead, false, -1.0f, false);
    CHECK(besideJoin == RC::DirectJoin::Straight);
    CHECK(od::FollowerWalk(besideJoin, 1.0f, 2.0f, 3.0f, 5.0f, 6.0f, 4.0f).launch);
    // One on a ledge 2.5 yd below the lead bot with no path and no own line: the step is refused too-far, naming it; nothing moves.
    od::DirectFollower ledge;
    ledge.name = "Mledger";
    ledge.horizontalToLead = 6.0f;
    ledge.verticalToLead = -2.5f;
    party.push_back(ledge);
    j = od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, true, party);
    CHECK(!j.ok && j.code == "too-far" && DR::DirectStragglerName(j.text) == "Mledger");
    CHECK(!od::FollowerWalk(RC::DirectJoin::None, 1.0f, 2.0f, 3.0f, 5.0f, 6.0f, 4.0f).ok);
    // Its own line to the point (in reach and in sight on the lead bot's floor) is a join of its own kind.
    party.back().verticalToLead = 0.5f;
    party.back().ownLine = true;
    CHECK(od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, true, party).ok);
    CHECK(RC::ChooseDirectJoin(party.back().horizontalToLead, party.back().verticalToLead, false, false, -1.0f, true) ==
        RC::DirectJoin::Own);
    od::DirectWalk ownWalk = od::FollowerWalk(RC::DirectJoin::Own, 1.0f, 2.0f, 3.0f, 5.0f, 6.0f, 4.0f);
    CHECK(ownWalk.ok && !ownWalk.launch && ownWalk.x == 5.0f && ownWalk.z == 4.0f);
    // A dead follower alone does not stop the step (the living party crosses); it is named first when the step is refused anyway.
    party.pop_back();
    od::DirectFollower b;
    b.name = "Mdps";
    b.alive = false;
    party.push_back(b);
    CHECK(od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, true, party).ok);
    od::DirectFollower behind;
    behind.name = "Mbehind";
    behind.horizontalToLead = 12.0f;
    party.push_back(behind);
    j = od::JudgeDirect("Mtank", 10.0f, 1.0f, true, 20.0f, 20.0f, true, party);
    CHECK(!j.ok && DR::DirectStragglerName(j.text) == "Mdps");
    CHECK(j.text.find("is not with Mtank (dead)") != std::string::npos);
    CHECK(DR::IsPathRefusal("no-ground: x") && DR::IsPathRefusal("no-los: x"));

    // targets: the invalid-target prefix the pull rules read (DungeonRunPolicy.h:8161 compare(0, 14, "invalid-target"))
    RC::TargetFacts t;
    j = od::JudgeTarget(t);
    CHECK(!j.ok && j.text.compare(0, 14, "invalid-target") == 0);
    t.found = t.inWorld = t.alive = t.attackable = t.visible = true;
    CHECK(od::JudgeTarget(t).ok);
    t.attackable = false;
    CHECK(od::JudgeTarget(t).text.compare(0, 14, "invalid-target") == 0);
    t.attackable = true;
    t.alive = false;
    CHECK(od::JudgeTarget(t).code == "dead-target");
    t.alive = true;
    t.groupMemberOrBot = true;
    CHECK(od::JudgeTarget(t).code == "invalid-target");
    t.groupMemberOrBot = false;
    t.visible = false;
    CHECK(od::JudgeTarget(t).code == "no-target");

    // ack and ProtocolSafe
    CHECK(od::AckText("party", 5) == "party 5");
    CHECK(od::RefusalText("failed", "a|b\nc") == "failed: a b c");
}

struct FakeHost
{
    std::map<int, std::pair<uint32_t, std::string>> last;   // bot -> (seq, result)
    od::SlotResult Look(int bot, uint32_t seq) const
    {
        od::SlotResult r;
        auto it = last.find(bot);
        if (it == last.end())
            return r;
        if (it->second.first > seq)
            r.state = od::SlotState::Superseded;
        else if (it->second.first == seq && it->second.second == "ok")
            r.state = od::SlotState::Ok;
        else if (it->second.first == seq && it->second.second.compare(0, 5, "fail:") == 0)
        {
            r.state = od::SlotState::Failed;
            r.result = it->second.second;
        }
        return r;
    }
};

static void TestSettle()
{
    FakeHost host;
    auto const look = [&](int bot, uint32_t seq) { return host.Look(bot, seq); };
    od::PendingOrder<int> pending;
    pending.order = "pull 5 body";
    pending.queuedMs = 1000;
    pending.slots.push_back({ 1, 10, true });
    std::string failure;
    // queued: waits
    host.last[1] = { 10, "queued" };
    CHECK(!od::Settle(pending, 2000, look, failure) && failure.empty());
    // ok: settled, no failure
    host.last[1] = { 10, "ok" };
    CHECK(od::Settle(pending, 2000, look, failure) && failure.empty());
    // fail: settled with a failure text in the refusal shape
    host.last[1] = { 10, "fail:pull" };
    CHECK(od::Settle(pending, 2000, look, failure) && failure.compare(0, 8, "failed: ") == 0 && failure.find("fail:pull") != std::string::npos);
    // CODEX r8: a wait's walker pull whose exact unit is gone (or no longer vetted) when the bot ran it keeps its own code, so the
    // policy re-reads the walker instead of pausing on a generic failure; every other failure stays `failed`.
    host.last[1] = { 10, "fail:invalid-target" };
    CHECK(od::Settle(pending, 2000, look, failure) && failure.compare(0, 16, "invalid-target: ") == 0);
    CHECK(od::FailureOf("fail:invalid-target").compare(0, 16, "invalid-target: ") == 0);
    CHECK(od::FailureOf("fail:pullback").compare(0, 8, "failed: ") == 0);
    // never ran: expires after 20 s
    host.last[1] = { 10, "queued" };
    CHECK(!od::Settle(pending, 1000 + od::kPendingExpiryMs, look, failure));
    CHECK(od::Settle(pending, 1001 + od::kPendingExpiryMs, look, failure) && failure.find("fail:expired") != std::string::npos);
    // superseded by a later order of the same bot: says nothing
    host.last[1] = { 11, "ok" };
    CHECK(od::Settle(pending, 2000, look, failure) && failure.empty());

    // party-wide: one success is enough, a failure of the others is no failure; a helper's failure is ignored
    od::PendingOrder<int> party;
    party.order = "focus 5";
    party.queuedMs = 0;
    party.slots.push_back({ 1, 20, true });
    party.slots.push_back({ 2, 21, true });
    party.slots.push_back({ 3, 22, false });
    host.last[1] = { 20, "fail:focus" };
    host.last[2] = { 21, "queued" };
    host.last[3] = { 22, "fail:follow" };
    CHECK(!od::Settle(party, 100, look, failure));              // bot 2 is still to run
    host.last[2] = { 21, "ok" };
    CHECK(od::Settle(party, 100, look, failure) && failure.empty());
    host.last[2] = { 21, "fail:focus" };
    CHECK(od::Settle(party, 100, look, failure) && !failure.empty());   // every decisive bot failed
    host.last[3] = { 22, "ok" };
    CHECK(od::Settle(party, 100, look, failure) && !failure.empty());   // a helper's success does not rescue it

    // a direct step's crossing: every member must carry it out, so one failure fails the order and every other success is no rescue
    od::PendingOrder<int> crossing;
    crossing.order = "move 5.0 0.0 0.0 direct";
    crossing.queuedMs = 100;
    crossing.slots.push_back({ 1, 30, false, true });
    crossing.slots.push_back({ 2, 31, false, true });
    host.last[1] = { 30, "ok" };
    host.last[2] = { 31, "queued" };
    CHECK(!od::Settle(crossing, 100, look, failure));                    // the second crossing is still to run
    host.last[2] = { 31, "fail:liquid" };
    CHECK(od::Settle(crossing, 100, look, failure) && failure.compare(0, 8, "failed: ") == 0 &&
        failure.find("fail:liquid") != std::string::npos);
    host.last[2] = { 31, "ok" };
    CHECK(od::Settle(crossing, 100, look, failure) && failure.empty());  // every member crossed
    host.last[1] = { 30, "queued" };
    host.last[2] = { 31, "ok" };
    CHECK(!od::Settle(crossing, 100 + od::kPendingExpiryMs, look, failure));  // the lead's engine has not run it yet
    CHECK(od::Settle(crossing, 101 + od::kPendingExpiryMs, look, failure) && failure.find("fail:expired") != std::string::npos);
}

static void TestWadeGate()
{
    // WadeOrder's permission (DungeonRun::MoveMayWade: the origin flag and a live plan step): a move the run issues for
    // itself may wade shallow water on any leg. The wet bit (ai::kPlanFlagWadeOk) is plan data, not an input, and the wade
    // rule (TbRunLiquid.h, test_run_liquid) judges the depth of every sample, so the permission never lets deep water by.
    CHECK(DR::MoveMayWade(true, true));
    CHECK(!DR::MoveMayWade(false, true));                     // a player's `.tb cmd move`: never the permission (RFC rule)
    CHECK(!DR::MoveMayWade(false, false));                    // a player's order with no run behind it
    CHECK(!DR::MoveMayWade(true, false));                     // the run has no plan, or its step is past the plan's end
    // The bit still marks the probed shallow hops, and the loader keeps refusing it on other row kinds.
    ai::PlanStep move;
    move.kind = ai::PlanStepKind::Move;
    move.flags = ai::kPlanFlagWadeOk;
    CHECK(ai::NormalizePlanStep(move) == ai::PlanStepRefusal::None && (move.flags & ai::kPlanFlagWadeOk));
    ai::PlanStep hold;
    hold.kind = ai::PlanStepKind::Hold;
    hold.flags = ai::kPlanFlagWadeOk;
    CHECK(ai::NormalizePlanStep(hold) == ai::PlanStepRefusal::BadParam);
}

static void TestCommanderP3()
{
    // `hold` verb + 32-hex guid targets for pull/pullback/attack/focus
    CHECK(Parse("hold").verb == od::Verb::Hold);
    CHECK(Parse("HOLD").verb == od::Verb::Hold);
    Parse("hold now", false);
    CHECK(CodeOf("hold now") == "invalid");

    std::string const hexGuid = "2000000000000000000000000000002A";
    od::Parsed p = Parse("pull " + hexGuid);
    CHECK(p.verb == od::Verb::Pull && p.handle == 0 && p.targetToken == hexGuid);
    p = Parse("pullback " + hexGuid);
    CHECK(p.verb == od::Verb::Pullback && p.handle == 0 && p.targetToken == hexGuid);
    p = Parse("attack " + hexGuid + " Mdpsa");
    CHECK(p.verb == od::Verb::Attack && p.handle == 0 && p.targetToken == hexGuid && p.bot == "Mdpsa");
    p = Parse("focus " + hexGuid);
    CHECK(p.verb == od::Verb::Focus && p.handle == 0 && p.targetToken == hexGuid);

    // Invalid 32-hex edge cases (all-zero, wrong length, non-hex)
    for (char const* bad : {
             "pull 00000000000000000000000000000000",
             "pull 2000000000000000000000000000002",
             "attack 2000000000000000000000000000002AA",
             "focus 2000000000000000000000000000002G" })
    {
        Parse(bad, false);
        CHECK(CodeOf(bad) == "invalid");
    }

    // Table-driven parity: identical facts produce identical verdicts for run and commander.
    struct TargetCase
    {
        RC::TargetFacts facts;
        bool expectOk;
        char const* expectCode;
    };
    TargetCase const targetCases[] = {
        { { true, true, false, true, false, true, true }, true, "" },
        { { false, false, false, false, false, false, false }, false, "invalid-target" },
        { { true, false, false, false, false, false, false }, false, "invalid-target" },
        { { true, true, false, false, false, false, false }, false, "dead-target" },
        { { true, true, false, true, true, false, false }, false, "friendly" },
        { { true, true, false, true, false, false, false }, false, "invalid-target" },
        { { true, true, false, true, false, true, false }, false, "no-target" },
        { { true, true, true, true, false, true, true }, false, "invalid-target" },
    };
    for (TargetCase const& tc : targetCases)
    {
        od::Judged const runJudge = od::JudgeTarget(tc.facts);
        od::Judged const cmdJudge = od::JudgeTarget(tc.facts);
        CHECK(runJudge.ok == tc.expectOk && cmdJudge.ok == tc.expectOk);
        CHECK(runJudge.code == tc.expectCode && cmdJudge.code == tc.expectCode);
        CHECK(runJudge.text == cmdJudge.text);
    }

    // Move parity: same MoveFacts yield identical verdicts regardless of fromRun.
    for (bool fromRun : { true, false })
    {
        RC::MovePoint origin{ 0.0f, 0.0f, 0.0f };
        RC::MovePoint dest{ 20.0f, 0.0f, 0.0f };
        RC::MoveFacts okFacts = RC::LeadMoveFacts(origin, dest, 0x0001u, 0.0f, 20.0f, 150.0f, false, fromRun);
        CHECK(od::JudgeMove(okFacts).ok);
        RC::MoveFacts noPathFacts = RC::LeadMoveFacts(origin, dest, 0x0008u, 10.0f, 0.0f, 150.0f, false, fromRun);
        od::Judged const j = od::JudgeMove(noPathFacts);
        CHECK(!j.ok && j.code == "unreachable");
    }
    // Direct-move precheck order: distance check before queue check, queue check before ground/LOS/follower pathfinding.
    {
        CHECK(od::DirectStepPrecheck(40.0f, 0.0f, false).code == "too-far");
        CHECK(od::DirectStepPrecheck(10.0f, 12.0f, false).code == "too-far");
        CHECK(od::DirectStepPrecheck(10.0f, 1.0f, false).code == "queue-full");
        CHECK(od::DirectStepPrecheck(10.0f, 1.0f, true).ok);
    }
}

int main()
{
    TestParse();
    TestTexts();
    TestSettle();
    TestCommanderP3();
    TestWadeGate();
    if (g_fail)
    {
        std::printf("RESULT: FAIL (%d of %d checks)\n", g_fail, g_checks);
        return 1;
    }
    std::printf("RESULT: PASS (%d checks)\n", g_checks);
    return 0;
}
