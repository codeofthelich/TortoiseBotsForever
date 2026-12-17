// Slice 9, package O9 (object, loot and use tasks): the PURE half (forever/docs/SLICE9-DOORS-NOTES.md). Plain data in, plain data out: no core and no legacy
// type, so forever/tools/test_run_tasks.cpp runs it standalone, next to the run leader's own header (runtime/DungeonRunPolicy.h), which proves that every answer
// text is the one the policy parses (LootRefusalOpen, TaskResendable, GoneIsDone).
//
// What is here: the order grammar of `open`, `loot`, `lootmethod`, `use`, `gossip`, `buy` and `quest` (the policy's own strings), the verdicts of the lock and of the loot window, the
// task clock (the Turtle machine of runtime/RemoteCommanderTasks.h: walk, act, result, one task per bot) as ONE function over an observation of the world,
// and the loot-method rule. The core half (TbRunTasks.cpp) fills the observation from the core's public API and carries out what this half decides.
//
// Everything the module cannot do on ForeverCore is refused with a code, never answered "ok" (findings rule of slice 1): a lock whose key the bot does
// not carry (the core's `Use` would not look: the host does), an item with no castable on-use effect. Every loot method is carried out; the run itself
// goes on only under group loot and need-before-greed (TbRollMethodsPure.h).
#pragma once

#include "runtime/GossipOrderPolicy.h"
#include "runtime/RemoteCommanderPolicy.h"
#include "forever/src/host/TbRollMethodsPure.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace run
{
namespace tasks
{
namespace RC = ::TortoiseBots::RemoteCommander;

// Validate the complete roster before the first click. The policy keeps
// these same sorted player IDs for the eventual landing proof.
template<class Member, class Identify, class Click>
std::uint32_t ClickPortalParty(std::vector<std::uint64_t> const& expected, std::vector<Member> const& bots,
    Identify identify, Click click)
{
    std::vector<std::uint64_t> ids;
    for (auto bot : bots)
        ids.push_back(identify(bot));
    std::sort(ids.begin(), ids.end());
    if (ids.empty() || !ids.front() || ids != expected || std::adjacent_find(ids.begin(), ids.end()) != ids.end())
        return 0;
    std::uint32_t sent = 0;
    for (auto bot : bots)
    {
        if (!click(bot))
            break;
        ++sent;
    }
    return sent;
}

// Check the whole roster and all refusal conditions before moving anyone. Keep
// the lead available to the regular bring path until all followers have started.
// A nonzero dispatch is outstanding until the policy observes every landing.
template<class Member, class Identify, class Ready, class Send>
std::uint32_t BringPortalParty(std::vector<std::uint64_t> const& expected, std::vector<Member> const& bots,
    Member lead, Identify identify, Ready ready, Send send)
{
    std::vector<std::uint64_t> ids;
    for (auto bot : bots)
        ids.push_back(identify(bot));
    std::sort(ids.begin(), ids.end());
    if (ids.empty() || !ids.front() || ids != expected || std::adjacent_find(ids.begin(), ids.end()) != ids.end() ||
        std::count(bots.begin(), bots.end(), lead) != 1 || !std::all_of(bots.begin(), bots.end(), ready))
        return 0;
    std::uint32_t sent = 0;
    for (auto bot : bots)
        if (bot != lead)
        {
            if (!send(bot))
                return sent;
            ++sent;
        }
    return sent + (send(lead) ? 1u : 0u);
}

// ---- the numbers ----
constexpr float kEntrySearchYd = 5.0f;          // spec 7: a plan row names an object by entry and point; a spawn farther than this from the point is not "it" (never another one of the entry)
constexpr float kCorpseRangeYd = 5.0f;          // a corpse is looted from this close (the core accepts 30: AELootCreatureCheck::LootDistance, LootHandler.cpp:45)
constexpr uint32_t kWalkReorderMs = 3000;       // a bot standing still short of its stand is sent to it again this often
constexpr uint32_t kScriptSettleMs = 1500;      // a goober's script may answer the use without changing the goober's own state (the Defias Cannon sets the Iron Clad Door instead)
constexpr uint32_t kTaskCapMs = 60000;          // the whole task, walk and act: the policy's own cap is 90 s (kTaskCapMs there)
constexpr uint32_t kActRewalks = 3;             // an NPC that left interaction range after a refused act is walked to this many times before the refusal stands
constexpr uint32_t kFreeSlotsFloor = 2;         // the carrier keeps this many free bag slots (spec 5d); a loot order that needs a new slot below it is left alone
constexpr int kLootNone = -1;                   // the policy's "no group / not a method it knows" (Facts::lootMethod)

// ---- the words the policy matches (runtime/DungeonRunPolicy.h kLootRightsText, kLootEmptyText, TaskResendable, GoneIsDone) ----
inline char const* LootRightsText() { return "nothing this bot may loot"; }
inline char const* LootEmptyText() { return "Nothing is left to loot"; }

// #940: a game object the loot code finds empty (ai::LootObject IsEmpty) either reads open now or is one the loot code will
// not touch (the bot's skip list, not a chest, a lock it has no way to open, a chest not ready yet). Open is a chest only:
// no longer spawned, its loot state activated or just deactivated (the core's LootState: GO_NOT_READY 0, GO_READY 1,
// GO_ACTIVATED 2, GO_JUST_DEACTIVATED 3), in use, or its state no longer the closed one. GO_NOT_READY is a chest the
// core has not made ready yet (a fresh spawn before its update), never proof of an opening. Only an open chest says "the
// chest is open already" (runtime/DungeonRunPolicy.h kLootChestOpenText): a step with no item counts that as looted,
// the rest keeps its pause.
constexpr uint32_t kLootStateNotReady = 0, kLootStateReady = 1, kLootStateActivated = 2, kLootStateJustDeactivated = 3;
inline bool ChestReadsOpen(bool isChest, bool spawned, uint32_t lootState, bool inUse, bool goStateReady)
{
    if (!isChest || lootState == kLootStateNotReady)
        return false;
    return !spawned || lootState == kLootStateActivated || lootState == kLootStateJustDeactivated || inUse || !goStateReady;
}
inline char const* LootChestOpenText() { return "The object cannot be looted right now: the chest is open already (used, or despawning)."; }
inline char const* LootObjectSkippedText() { return "The object cannot be looted by this bot (on its skip list, not a chest, or a lock it has no way to open)."; }

// The answer to a chest the bot's loot code refuses (LootObject::IsLootPossible's why, #874): the condition by name, so a stalled chest says which
// one held it ("bags-full", "not-for-quest", "in-use", "key-missing", ...) instead of a guess list.
inline std::string LootRefusalText(std::string const& why)
{
    std::string plain;
    if (why == "bags-full")
        plain = "its bags are full";
    else if (why == "not-for-quest" || why == "no-quest-items")
        plain = "the contents are quest-only and this bot has no use for them";
    else if (why == "in-use")
        plain = "the object is in use or already open";
    else if (why == "key-missing")
        plain = "the lock needs a key the bot does not carry";
    else if (why == "no-skill" || why == "skill-too-low")
        plain = "the lock needs a skill the bot lacks";
    else if (why == "no-object")
        plain = "the object is gone or no longer lootable";
    else
        plain = "the loot code refused it";
    return "Nothing in it for this bot: " + plain + " (refused: " + (why.empty() ? std::string("unknown") : why) + ").";
}

// ---- the grammar ----
enum class Verb : uint8_t { None, Open, Loot, LootMethod, Use, Gossip, Buy, Quest };
enum class OwnerKind : uint8_t { Run, Commander };

struct TaskOrder
{
    Verb verb = Verb::None;
    RC::TargetSpec spec;            // open, loot, use, gossip: the target as the policy typed it (a handle of ReadFacts, or entry:id@x,y,z)
    std::string bot;                // open, loot, use, gossip
    uint32_t itemId = 0;            // loot: only this item (0 = everything); use: the item; buy: the item bought; quest: the quest id
    uint32_t count = 0;             // buy: how many to buy
    std::vector<uint64_t> skip;     // loot: the handles its entry search leaves out (a corpse this run already answered gone or empty)
    int method = -1;                // lootmethod: RC::kLoot*
    int threshold = 0;
    bool hasThreshold = false;
    GossipOrder::Request gossip;    // gossip: the NPC's entry, the bot and the menu line (index or text; both empty = list the menu)
    std::string sourceOrder;        // the raw order text this task was parsed from (read back to tell whose task answer it is)
};

// Convert a ForeverCore GossipOptionNpc value to GossipOrder::Option. On this core a DATABASE menu item is added with sender = the menu id and action = the
// order index (Player::PrepareGossipMenu, GossipMenu::AddMenuItem(item, MenuID, OrderIndex)), so neither field is the plain/service word the policy reads;
// the option's own TYPE is (GossipOptionNpc::None = a plain gossip line, everything else a service: vendor, taxi, trainer, spirit healer, innkeeper/binder,
// banker, battlemaster, auctioneer, stablemaster, mailbox, talent ...). The mapping hands the policy the database shape it knows: sender 0, action
// GOSSIP_OPTION_GOSSIP (1) for None and 0 for every service (0 is a value the policy refuses: it is not GOSSIP_OPTION_GOSSIP).
inline ::TortoiseBots::GossipOrder::Option MakeGossipOption(std::string const& text, uint32_t optionNpc, bool coded)
{
    ::TortoiseBots::GossipOrder::Option opt;
    opt.text = text;
    opt.coded = coded;
    opt.sender = 0;
    opt.action = optionNpc == 0 ? ::TortoiseBots::GossipOrder::kOptionGossip : 0;
    return opt;
}

inline char const* VerbName(Verb v)
{
    switch (v)
    {
        case Verb::Open: return "open";
        case Verb::Loot: return "loot";
        case Verb::LootMethod: return "lootmethod";
        case Verb::Use: return "use";
        case Verb::Gossip: return "gossip";
        case Verb::Buy: return "buy";
        case Verb::Quest: return "quest";
        default: return "none";
    }
}

// `words` = the order split by RC::SplitOrderArgs, the verb word first and lower case. False with a code and a message in the legacy words.
inline bool ParseTaskNumber(std::string const& token, uint32_t& out)
{
    out = 0;
    if (token.empty() || token.size() > 10)
        return false;
    uint64_t value = 0;
    for (char c : token)
    {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + static_cast<uint64_t>(c - '0');
        if (value > 0xFFFFFFFFull)
            return false;
    }
    if (!value)
        return false;
    out = static_cast<uint32_t>(value);
    return true;
}

inline bool ParseTaskOrder(std::string const& verb, std::vector<std::string> const& args, TaskOrder& out, std::string& code, std::string& message)
{
    out = TaskOrder();
    auto const invalid = [&](std::string const& usage)
    {
        code = "invalid";
        message = "Usage: " + usage;
        return false;
    };
    if (verb == "loot")
    {
        RC::LootOrder request;
        if (!RC::ParseLootOrder(args, request))
            return invalid("loot <corpse or object handle | entry:<id>@x,y,z> <bot> [itemId] [skip:<handle>[+<handle>]]");
        out.verb = Verb::Loot;
        out.spec = request.spec;
        out.bot = request.bot;
        out.itemId = request.itemId;
        out.skip = request.skip;
        return true;
    }
    if (verb == "open")
    {
        RC::OpenOrder request;
        if (!RC::ParseOpenOrder(args, request))
            return invalid("open <object handle | entry:<id>@x,y,z> <bot>");
        out.verb = Verb::Open;
        out.spec = request.spec;
        out.bot = request.bot;
        return true;
    }
    if (verb == "lootmethod")
    {
        int method = 0, threshold = 0;
        if (args.empty() || args.size() > 2 || !RC::ParseLootMethod(args[0], method) || (args.size() == 2 && !RC::ParseLootThreshold(args[1], threshold)))
            return invalid("lootmethod <ffa|group|rr|master|nbg> [threshold 2-5 or uncommon/rare/epic/legendary]");
        out.verb = Verb::LootMethod;
        out.method = method;
        out.threshold = threshold;
        out.hasThreshold = args.size() == 2;
        return true;
    }
    if (verb == "use")
    {
        RC::UseOrder request;
        if (!RC::ParseUseOrder(args, request))
            return invalid("use <itemId> <bot> [target]");
        out.verb = Verb::Use;
        out.itemId = request.itemId;
        out.bot = request.bot;
        out.spec = request.spec;
        return true;
    }
    if (verb == "gossip")
    {
        // The policy's own grammar (`gossip <entry> <bot> <index | "text">`, GossipOrder::ParseRequest): an index is 1-based.
        std::string rest;
        for (size_t i = 0; i < args.size(); ++i)
            rest += (i ? " " : "") + args[i];
        if (!GossipOrder::ParseRequest(rest, out.gossip))
            return invalid("gossip <npc entry> <bot> <option number 1-15 | \"option text\">");
        out.verb = Verb::Gossip;
        out.bot = out.gossip.bot;
        // The target is the NPC by entry (BeginTask looks it up near the bot). Without it the spec read as a handle of an earlier
        // read and every run gossip was refused `invalid-target` (Shadowfang Keep live run, 2026-11-23: "cmd gossip 3850 Dmtank 1
        // refused: invalid-target: No corpse or game object with that handle ...").
        out.spec.entry = out.gossip.entry;
        return true;
    }
    if (verb == "buy")
    {
        // `buy <vendor entry> <bot> <item> <count>`: the run's own quest step walks the bot to the vendor and buys the
        // item. A commander's `.tb cmd` is refused by the executor, not here.
        uint32_t vendor = 0, count = 0;
        if (args.size() != 4 || !ParseTaskNumber(args[0], vendor) || !RC::ParseItemId(args[2], out.itemId) ||
            !ParseTaskNumber(args[3], count) || count > 255)
            return invalid("buy <vendor entry> <bot> <itemId> <count 1-255>");
        out.verb = Verb::Buy;
        out.spec.entry = vendor;
        out.bot = args[1];
        out.count = count;
        return true;
    }
    if (verb == "quest")
    {
        // `quest <npc entry> <bot> <questId>`: accept the quest from the NPC (when the bot has not taken it) and turn it
        // in. The quest id is read as an item id (1-999999); the step's own repeat count repeats the order.
        uint32_t npc = 0;
        if (args.size() != 3 || !ParseTaskNumber(args[0], npc) || !RC::ParseItemId(args[2], out.itemId))
            return invalid("quest <npc entry> <bot> <questId>");
        out.verb = Verb::Quest;
        out.spec.entry = npc;
        out.bot = args[1];
        return true;
    }
    code = "invalid";
    message = "Not a task order.";
    return false;
}

// ---- verdicts that need no world ----

// `use <item>` at the console: `.tb cmd` does not carry an item order; the run's own use_item steps are carried out by the task module,
// and the console casts an item with `.tb use <character> <item id>`. The text names both, so nothing reads as a missing port.
inline char const* UseUnsupportedText() { return "using an item is not carried out by `.tb cmd` (a run's own use_item step is); the console command `.tb use <character> <item id>` casts an item"; }

// `lootmethod`: the methods the module carries out. The core's own handler refuses a threshold below uncommon (GroupHandler.cpp HandleSetLootMethodOpcode).
struct MethodVerdict
{
    bool ok = true;
    std::string code;
    std::string text;
};

inline MethodVerdict JudgeLootMethod(TaskOrder const& order)
{
    MethodVerdict v;
    // Every method is carried out (the bots vote group loot and need-before-greed; under free-for-all, round robin and master loot they stay silent
    // and the human master distributes). Only the threshold is judged: the core's own handler refuses below uncommon.
    if (order.hasThreshold && (order.threshold < 2 || order.threshold > 5))
    {
        v.ok = false;
        v.code = "invalid";
        v.text = "The core accepts a loot threshold from uncommon (2) to legendary (5).";
    }
    return v;
}

enum class LootMasterTarget : uint8_t { Empty, BoundMaster, GroupLeader };

// Core HandleSetLootMethodOpcode rejects MASTER_LOOT when LootMasterGUID is not a group member.
inline LootMasterTarget ChooseLootMaster(int policyMethod, bool boundHumanMasterInGroup)
{
    if (policyMethod != RC::kLootMaster)
        return LootMasterTarget::Empty;
    return boundHumanMasterInGroup ? LootMasterTarget::BoundMaster : LootMasterTarget::GroupLeader;
}

// Whose session sends the loot-method packet: the core's handler acts for the session's own character and only when it leads the
// group. A remote binding's lead bot leads; an in-party binding's caller leads and the lead bot does not, so the caller's own
// session must speak for it. `None` when neither leads: the order is refused rather than sent into a handler that would ignore it.
enum class LootMethodActor : uint8_t { None, Caller, Lead };

inline LootMethodActor LootMethodActorFor(bool callerLeads, bool leadLeads)
{
    if (callerLeads)
        return LootMethodActor::Caller;
    if (leadLeads)
        return LootMethodActor::Lead;
    return LootMethodActor::None;
}

// The loot method of a core group as the policy reads it (Facts::lootMethod): the five 1.12 methods keep their numbers; anything else (the core's
// PERSONAL_LOOT = 5, a method the 1.12 policy does not know) reads as "no" (-1): the loot step then pauses instead of guessing.
inline int PolicyLootMethod(uint32_t coreMethod)
{
    switch (coreMethod)
    {
        case 0: return RC::kLootFfa;
        case 1: return RC::kLootRoundRobin;
        case 2: return RC::kLootMaster;
        case 3: return RC::kLootGroup;
        case 4: return RC::kLootNeedBeforeGreed;
        default: return kLootNone;
    }
}

// The free-for-all detour's saved method is put back only while the group still runs free-for-all: a method a
// player chose since (or one already put back) is never overwritten, the saved state is dropped instead.
inline bool LootRestoreStillFfa(int coreMethod)
{
    return PolicyLootMethod(static_cast<uint32_t>(coreMethod)) == RC::kLootFfa;
}

// Saved detour state belongs strictly to `savedGroup`: if the holder currently has no group, wait; if the group
// changed (including stale-record retries in a different FFA party) or is no longer FFA, drop it without touching
// the current party's settings.
enum class LootRestoreCheck : std::uint8_t
{
    WaitNoGroup = 0,
    ClearDrop,
    Restore,
};

inline LootRestoreCheck JudgeLootRestore(std::uint64_t savedGroup, std::uint64_t currentGroup, int coreMethod)
{
    if (!currentGroup)
        return LootRestoreCheck::WaitNoGroup;
    if (!savedGroup || currentGroup != savedGroup || !LootRestoreStillFfa(coreMethod))
        return LootRestoreCheck::ClearDrop;
    return LootRestoreCheck::Restore;
}

// A refused restore is retried on paused ticks; its log line is throttled to the first refusal and then one per interval.
constexpr uint32_t kLootRestoreRefusedLogMs = 30000;
inline bool LootRestoreLogDue(uint32_t nowMs, uint32_t lastMs)
{
    return lastMs == 0 || static_cast<uint32_t>(nowMs - lastMs) >= kLootRestoreRefusedLogMs;
}

// The loot method a run may go on with (packages C9 and O9): group loot and need-before-greed, at the start and for the whole run (the table both gates
// read, TbRollMethodsPure.h). Others are named, so the supervisor can set it back. A method changed under a running run leaves a chest or corpse to rules
// the policy does not know (rolls it cannot vote, items to chance), so the run pauses and no loot or object act starts until it is group loot or
// need-before-greed again.
inline bool RunLootMethodOk(int policyMethod, std::string& why)
{
    if (rollmethods::RunMayUseMethod(policyMethod))
        return true;
    why = policyMethod == kLootNone ? std::string("the group's loot method is one the policy does not know (personal loot)")
                                    : std::string("the group's loot method is ") + RC::LootMethodName(policyMethod) + ", not group loot or need-before-greed";
    return false;
}

// The free bag slots a start needs (spec 5d: at least 12). `free` is the number of empty inventory slots the bot counts.
constexpr uint32_t kStartFreeSlots = 12;
inline bool StartBagsOk(uint32_t freeSlots) { return freeSlots >= kStartFreeSlots; }

// One member's bags at a start: the empty inventory slots it counts and the slots its own disposable
// junk can free (the picks of the loot code's room-making rule: grey or white junk it does not need,
// cheapest first; 0 for an autonomous alt, which throws nothing out).
struct StartBagsMember
{
    uint32_t freeSlots = 0;
    uint32_t reliefSlots = 0;
};

// What a start does about the party's bags: `clean` is the slots to free per member. A member that is
// ready is left alone; a member short of the floor loses exactly its shortfall. The whole party either
// cleans or the start refuses (`refuseAt` is the first member whose junk cannot cover its shortfall):
// a partial clean that still refuses would cost the junk for nothing.
struct StartBagsPlan
{
    std::vector<uint32_t> clean;
    bool refuse = false;
    size_t refuseAt = 0;
};

inline StartBagsPlan PlanStartBags(std::vector<StartBagsMember> const& members)
{
    StartBagsPlan plan;
    plan.clean.assign(members.size(), 0);
    for (size_t i = 0; i < members.size(); ++i)
    {
        if (StartBagsOk(members[i].freeSlots))
            continue;
        uint32_t const shortfall = kStartFreeSlots - members[i].freeSlots;
        if (members[i].reliefSlots < shortfall)
        {
            plan.refuse = true;
            plan.refuseAt = i;
            for (uint32_t& slots : plan.clean)
                slots = 0;
            return plan;
        }
        plan.clean[i] = shortfall;
    }
    return plan;
}

// ---- the lock (RCT CheckLock on the core's lock row) ----
struct LockJudgement
{
    bool ok = true;
    std::string code;
    std::string text;
};

inline LockJudgement JudgeLock(RC::LockFacts const& facts)
{
    LockJudgement j;
    RC::LockVerdict const v = RC::CheckLock(facts);
    if (v == RC::LockVerdict::Open)
        return j;
    j.ok = false;
    j.code = RC::LockVerdictCode(v);
    j.text = RC::LockVerdictText(v);
    return j;
}

// ---- a game object's state, as the plan reads it and as a use changes it ----
// The packed state of RC's JudgeObjectEffect: the loot state in the high bits, the go state in the low byte. A use changes one or the other.
inline uint32_t PackState(uint32_t lootState, uint32_t goState) { return (lootState << 8) | (goState & 0xFFu); }

// A door or a lever that is not at rest (state != ready, GO_STATE_READY 1) is already used: the core's `Use` TOGGLES a door (a second use closes it), so a
// door that is open is never used again; the step's goal holds and the answer says so (true, not "ok").
inline bool AlreadyUsed(uint32_t goState) { return goState != 1u; }

// ---- the task clock ----
enum class Kind : uint8_t { Open, Loot, Gossip, Use, Buy, Quest };

struct TaskRec
{
    Kind kind = Kind::Open;
    bool lootLike = false;          // loot window at the end: a corpse, or a chest
    bool corpse = false;            // the target is a creature corpse (else a game object)
    std::string gossipPicked;       // Gossip: the menu line whose option was selected (the answer's payload)
    uint32_t itemId = 0;
    RC::TaskState state;
    bool actStarted = false;
    uint32_t actTries = 0;
    uint32_t rewalks = 0;           // Buy/Quest/Gossip: walks sent after the NPC left interaction range
    uint32_t baseline = 0;          // the packed state of the object when the act began (Open on a door or lever)
    uint32_t atPointMs = 0;
    uint32_t sinceWalkOrderMs = kWalkReorderMs;   // the first look sends the bot (or finds it in range)
    uint32_t walkOrders = 0;
    uint32_t totalMs = 0;
    bool scriptUse = false;         // a goober: its script handles the use (GameObject::Use, GOOBER case: `OnGossipHello` / the linked event), so the object's own state may never change
    uint32_t actMs = 0;             // since the use was delivered
    std::string lastCode, lastMessage;
    uint32_t openSpell = 0;         // a chest: the opening cast the act started (0: none was running when the act returned)
    bool castSeen = false;          // a chest: an opening cast was seen at the act or at any later look
};

// The two item-use failures the policy sends the order again after (runtime/DungeonRunPolicy.h TaskResendable), and the texts both halves use.
inline char const* ItemCastNotStartedText() { return "The item's cast did not start."; }
inline char const* ItemCastInterruptedText() { return "The item's cast was interrupted before it finished."; }

// One unit's price at a vendor, with the core's Player::BuyItemFromVendorSlot arithmetic: ceil(buyPrice / buyCount),
// multiplied by the reputation discount in float, floored, at least one copper when the item costs anything, then
// the vendor-price aura percentage and the classic legacy (Bartering) percentage (each at least one copper).
inline uint64_t VendorUnitPrice(uint64_t buyPrice, uint32_t buyCount, float discount, float priceMod = 0.0f, int32_t legacyPct = 0)
{
    if (!buyPrice)
        return 0;
    uint64_t const count = buyCount ? buyCount : 1;
    uint64_t const unit = (buyPrice + count - 1) / count;
    float const scaled = float(unit) * discount;
    uint64_t price = scaled > 0.0f ? static_cast<uint64_t>(std::floor(double(scaled))) : 0;
    price = price ? price : 1;
    if (priceMod != 0.0f)
        price -= static_cast<uint64_t>(float(price) * priceMod / 100.0f);
    if (legacyPct && price)
    {
        int64_t const changed = int64_t(price) + int64_t(price) * legacyPct / 100;
        price = static_cast<uint64_t>(std::max<int64_t>(1, changed));
    }
    return price ? price : 1;
}

inline std::string VendorMoneyShortText(std::string const& bot, uint64_t money, uint32_t count, uint32_t itemId, uint64_t cost)
{
    std::string text = bot + " carries " + std::to_string(money) + " copper; " + std::to_string(count) + " x item " +
        std::to_string(itemId) + " cost " + std::to_string(cost) + " copper at this vendor. Give the bot money, then .bot run resume.";
    if (text.size() > 255)
        text.resize(255);
    return text;
}

inline RC::TaskKind ToRcKind(Kind kind)
{
    switch (kind)
    {
        case Kind::Open: return RC::TaskKind::Open;
        case Kind::Loot: return RC::TaskKind::Loot;
        case Kind::Gossip: return RC::TaskKind::Gossip;
        case Kind::Use: return RC::TaskKind::Use;
        // buy and quest walk to an NPC and act once: the act itself answers Done or Fail at its first call, so the
        // object task's walk machine carries the walk and the act never reaches ActDone.
        case Kind::Buy:
        case Kind::Quest: return RC::TaskKind::Open;
    }
    return RC::TaskKind::Open;
}

constexpr float kItemPointReach = 2.0f;
// Area effects such as Ritual Circle are refreshed once per second.
constexpr uint32_t kItemPointSettleMs = 1250;

inline TaskRec MakeRec(Kind kind, bool lootLike, bool corpse, uint32_t itemId, float startDistance, bool scriptUse = false,
    bool useAtPoint = false)
{
    TaskRec r;
    r.scriptUse = scriptUse;
    r.kind = kind;
    r.lootLike = lootLike;
    r.corpse = corpse;
    r.itemId = itemId;
    // An ordinary bag use has nothing to walk to: the cast starts where the bot stands (an item's own target, if any, is
    // the item or the caster), and a fight does not end it (RC::MakeInPlaceTask).
    r.state = kind == Kind::Use && !useAtPoint ? RC::MakeInPlaceTask(ToRcKind(kind))
                                : RC::MakeTask(ToRcKind(kind), startDistance, true, lootLike);
    return r;
}

// What the world shows at one look (every field is a plain read; the core half fills it).
struct Obs
{
    bool botAvailable = true;       // in the world, alive, not teleporting, not on a taxi, still the commander's
    bool hostBot = true;            // a module bot (h3::IsHostBot): an item use never runs on a player's character
    bool teleporting = false;
    bool inCombat = false;
    bool targetPresent = true;
    bool inRange = false;
    float distance = 0.0f;
    bool moving = false;            // the bot is walking
    bool walkOrderFailed = false;   // the engine ran the walk order and it failed
    std::string walkOrderText;
    // the act (an Open on a door or lever)
    bool objectPresent = true;
    uint32_t objectState = 0;       // PackState now
    // the act (a loot window)
    bool lootViewPresent = false;
    bool openingCastActive = false;
    bool watchFound = false;        // the ledger still holds this bot's watch
    bool windowFinished = false;
    bool windowRefused = false;
    uint32_t itemsTaken = 0;        // items the window gave (all of them, or only the ordered one)
    std::string looted;             // RC::FormatLootedItems
    // the act (a use_item from the bags)
    bool casting = false;           // the bot has a spell under way (the item's cast; the act is over when it is)
    bool castInterrupted = false;   // the core reported this cast broken (SMSG_SPELL_FAILURE / a late CAST_FAILED)
};

enum class Do : uint8_t { Wait, OrderWalk, BeginAct, Succeed, Fail };

struct Step
{
    Do what = Do::Wait;
    std::string code;               // Fail: the answer's code
    std::string message;            // Fail: the answer's words; Succeed: the payload ("opened", "7741:1,copper:30")
};

// The act's result is in.
inline bool ActDone(TaskRec const& r, Obs const& o)
{
    if (!r.actStarted)
        return false;
    // The core runs the choice inside the select handler (commands/Commander.cpp TaskActDone: "the act is over at once").
    if (r.kind == Kind::Gossip)
        return true;
    // buy and quest act synchronously in BeginAct: a Started answer is never given, and a look after one would read the
    // NPC as the "object" that must react.
    if (r.kind == Kind::Buy || r.kind == Kind::Quest)
        return true;
    // The item's cast is the act: it is over when the bot casts nothing any more (an instant use is over on the next look).
    if (r.kind == Kind::Use)
        return !o.casting;
    if (r.lootLike)
        return o.watchFound && o.windowFinished;
    return RC::JudgeObjectEffect(o.objectPresent, r.baseline, o.objectState) == RC::ObjectEffect::Reacted;
}

inline Step Failed(char const* code, std::string message)
{
    Step s;
    s.what = Do::Fail;
    s.code = code;
    s.message = std::move(message);
    return s;
}

// The success answer of a finished act.
inline Step Finished(TaskRec const& r, Obs const& o)
{
    if (r.kind == Kind::Gossip)
    {
        Step s;
        s.what = Do::Succeed;
        s.message = r.gossipPicked.empty() ? std::string("gossip") : r.gossipPicked;
        return s;
    }
    if (r.kind == Kind::Use)
    {
        Step s;
        s.what = Do::Succeed;
        s.message = "used";
        return s;
    }
    if (r.lootLike)
    {
        if (!o.watchFound)
            return Failed(RC::kCodeFailed, "The loot window was lost.");
        if (o.windowRefused)
            return Failed(RC::kCodeFailed, "The server refused the loot window (not this bot's loot under the group rules, or too far).");
        if (r.itemId && !o.itemsTaken)
            return Failed(RC::kCodeFailed, "That item was not in the loot for this bot (group rules, taken, or no room in its bags).");
        Step s;
        s.what = Do::Succeed;
        s.message = o.looted.empty() ? std::string("-") : o.looted;
        return s;
    }
    Step s;
    s.what = Do::Succeed;
    s.message = "opened";
    return s;
}

// One look at a running task, `diffMs` after the last (Commander.cpp StepCommanderTask, on plain data). A refused start of the act is told back with
// `NoteActStart`; the next look tries again while the bot may still act, up to RC::kActTries.
inline Step Advance(TaskRec& r, Obs const& o, uint32_t diffMs)
{
    // An item use runs on a module bot only, never on a player's character a commander named.
    if (r.kind == Kind::Use && !o.hostBot)
        return Failed(RC::kCodeUnavailable, "An item use runs on a bot, never on a player's character.");

    if (r.kind == Kind::Use && r.state.walks && r.state.stage == RC::TaskStage::Act && !r.actStarted && !o.inRange)
        return Failed(RC::kCodeUnreachable, "The carrier left the item use point before casting.");

    r.totalMs += diffMs;
    if (r.kind == Kind::Use && r.state.walks && r.state.stage == RC::TaskStage::Walk)
    {
        r.atPointMs = o.inRange && !o.moving ? r.atPointMs + diffMs : 0;
        if (o.inRange && o.botAvailable && !o.inCombat && r.atPointMs < kItemPointSettleMs)
        {
            if (r.totalMs >= kTaskCapMs)
                return Failed(RC::kCodeTimeout, "The carrier could not settle at the item use point.");
            return Step{};
        }
    }
    if (r.lootLike && o.openingCastActive)
        r.castSeen = true;
    if (r.actStarted)
        r.actMs += diffMs;

    // The item's cast is the act: it is over when the bar is gone, and interrupted when the core reported the cast
    // broken (its failure is kept beside the engine's queue; a completed or instant cast sends none). The act's own
    // clock is not used: a cast the caster's modifiers shorten would look broken next to the spell's base time.
    if (r.kind == Kind::Use && r.state.stage == RC::TaskStage::Act && r.actStarted && !o.casting && o.castInterrupted)
        return Failed(RC::kCodeFailed, ItemCastInterruptedText());

    RC::TaskFacts facts;
    facts.botAvailable = o.botAvailable;
    facts.teleporting = o.teleporting;
    facts.actStarted = r.actStarted;
    facts.inCombat = o.inCombat;
    facts.targetPresent = o.targetPresent;
    facts.inRange = o.inRange;
    facts.distance = o.distance;
    facts.actDone = r.state.stage == RC::TaskStage::Act && ActDone(r, o);

    // A used door that vanished (despawn, map change) is no "opened"; a use from the bags has no object to lose.
    if (o.botAvailable && r.state.stage == RC::TaskStage::Act && r.actStarted && !r.lootLike && r.kind != Kind::Gossip &&
        r.kind != Kind::Use && !o.objectPresent)
        return Failed(RC::kCodeFailed, "The object disappeared while the bot used it.");

    // A refused attempt that may pass the next look.
    if (RC::MayRetryAct(r.state, facts) && !r.actStarted && r.actTries > 0)
    {
        if (r.actTries >= RC::kActTries)
            return Failed(r.lastCode.empty() ? RC::kCodeFailed : r.lastCode.c_str(), r.lastMessage);
        if (!o.inRange && r.state.walks && r.lastCode == RC::kCodeUnreachable &&
            (r.kind == Kind::Buy || r.kind == Kind::Quest || r.kind == Kind::Gossip))
        {
            if (r.rewalks < kActRewalks)
            {
                r.state.stage = RC::TaskStage::Walk;
                r.sinceWalkOrderMs = kWalkReorderMs;
                ++r.rewalks;
                --r.actTries;
                Step s;
                s.what = Do::OrderWalk;
                return s;
            }
            return Failed(r.lastCode.empty() ? RC::kCodeFailed : r.lastCode.c_str(), r.lastMessage);
        }
        Step s;
        s.what = Do::BeginAct;
        return s;
    }

    if (r.totalMs >= kTaskCapMs && !facts.actDone)
        return Failed(RC::kCodeTimeout, "The task did not finish in " + std::to_string(kTaskCapMs / 1000) + " s.");

    // A goober whose use was delivered and whose own state did not change: the core's handler gives no answer, and the script's effect is on another object
    // (the cannon sets the Iron Clad Door). The use is reported as delivered, in those words (never "opened"); the plan's wait_object step reads the effect.
    if (r.scriptUse && r.actStarted && !facts.actDone && o.botAvailable && o.objectPresent && r.state.stage == RC::TaskStage::Act && r.actMs >= kScriptSettleMs)
    {
        Step s;
        s.what = Do::Succeed;
        s.message = "used: the object's script answers the use; its effect is read by the plan's next wait step";
        return s;
    }
    RC::TaskVerdict const verdict = RC::AdvanceTask(r.state, facts, diffMs);
    switch (verdict.step)
    {
        case RC::TaskStep::Wait:
        {
            Step s;
            if (r.state.stage == RC::TaskStage::Walk && o.botAvailable)
            {
                if (o.walkOrderFailed)
                    return Failed(RC::kCodeUnreachable, std::string("The bot could not walk to the object (") + o.walkOrderText + ").");
                r.sinceWalkOrderMs += diffMs;
                if (r.sinceWalkOrderMs >= kWalkReorderMs && !o.moving)
                {
                    r.sinceWalkOrderMs = 0;
                    ++r.walkOrders;
                    s.what = Do::OrderWalk;
                }
            }
            return s;
        }
        case RC::TaskStep::BeginAct:
        {
            Step s;
            s.what = Do::BeginAct;
            return s;
        }
        case RC::TaskStep::Succeed:
            return Finished(r, o);
        case RC::TaskStep::Fail:
        {
            std::string code = verdict.code;
            std::string message = verdict.message;
            if (code == RC::kCodeTimeout)
            {
                if (r.state.stage == RC::TaskStage::Act && !r.lastCode.empty() && !r.actStarted)
                {
                    code = r.lastCode;
                    message = r.lastMessage;
                }
                else if (r.lootLike && r.state.stage == RC::TaskStage::Act)
                {
                    message = std::string("Loot timed out: act-started=") + (r.actStarted ? "yes" : "no") +
                        ", watch=" + (o.watchFound ? "yes" : "no") +
                        ", loot-view=" + (o.lootViewPresent ? "yes" : "no") +
                        ", cast-active=" + (o.openingCastActive ? "yes" : "no") +
                        ", window-finished=" + (o.windowFinished ? "yes" : "no") +
                        ", in-range=" + (o.inRange ? "yes" : "no") +
                        ", items-taken=" + std::to_string(o.itemsTaken) +
                        ", open-spell=" + std::to_string(r.openSpell) +
                        ", cast-seen=" + (r.castSeen ? "yes" : "no") + ".";
                }
                else if (r.kind == Kind::Open && !r.lootLike && r.state.stage == RC::TaskStage::Act)
                {
                    code = RC::kCodeFailed;
                    message = "The object showed no change after the bot used it.";
                }
            }
            return Failed(code.c_str(), message);
        }
    }
    return Step();
}

// The core half tried to start the act: `started` it did; else `final` = no retry (the lock, the loot rights), or a refusal that may pass.
inline void NoteActStart(TaskRec& r, bool started, bool final, std::string const& code, std::string const& message)
{
    ++r.actTries;
    r.actStarted = started;
    if (started)
        return;
    r.lastCode = code;
    r.lastMessage = message;
    if (final)
        r.actTries = RC::kActTries;     // the next look answers with it
}

// A cast the act started (the 5 s Opening of a locked chest) runs inside the act stage, whose budget was read before the cast: the cast time still to run
// is added on top of the result wait, so a chest is not answered "No result came back in time" while its own cast is still running.
// Same rule and numbers as the Turtle glue (commands/Commander.cpp:5112-5146, RemoteCommander::ActBudgetAfterCast).
inline void NoteActCast(TaskRec& r, uint32_t castMs)
{
    r.state.actBudgetMs = RC::ActBudgetAfterCast(r.state, r.lootLike, castMs);
}

// ---- the target search of a by-entry order ----
// A candidate spawn of the entry. The nearest to the plan's point within kEntrySearchYd wins; equal distances go to the lowest key (RC::PickNearestEntry).
struct Candidate
{
    uint64_t key = 0;               // the handle (or a stable number) of the spawn
    float distance = 0.0f;          // from the plan's point
};

inline bool PickEntryTarget(std::vector<Candidate> const& candidates, uint64_t& key)
{
    std::vector<RC::EntryCandidate> list;
    for (Candidate const& c : candidates)
        list.push_back(RC::EntryCandidate{ c.key, c.distance });
    return RC::PickNearestEntry(list, kEntrySearchYd, key);
}

// ---- where an NPC the by-entry search did not find is (#1018) ----
// The words the gossip refusal adds when the map's instance script still holds a creature under the entry. Dead: "A dead one: <name>
// (<entry>) lies dead N yd away at x y z and respawns in <s> s (spawn timer)." (or "(no respawn timer)" when none runs): the run
// policy's dead-NPC wording (it reads the subject before "lies dead", the distance before "yd away" and the respawn part). Alive:
// "Instance script: <name> (<entry>) stands alive N yd away at x y z." (no "lies dead": the policy keeps waiting for it).
inline std::string GossipNpcWhereText(std::string const& name, uint32_t entry, bool alive, float distance, float x, float y, float z, int64_t respawnInS)
{
    char where[200];
    snprintf(where, sizeof(where), "%s (%u) %s %.0f yd away at %.1f %.1f %.1f", name.c_str(), entry, alive ? "stands alive" : "lies dead", distance, x, y, z);
    if (alive)
        return std::string(" Instance script: ") + where + ".";
    std::string const respawn = respawnInS > 0 ? " and respawns in " + std::to_string(respawnInS) + " s (spawn timer)." : " (no respawn timer).";
    return std::string(" A dead one: ") + where + respawn;
}

// Ownership check shared by BeginTask and Look for run tasks: a bot-led run binds followers to the lead bot,
// whereas a player-led run leaves every bot commanded by the human and keeps accepted followers in `bound`.
inline bool RunTaskBotOwned(bool playerLed, bool isLead, bool inAcceptedRoster, bool commanderMatches)
{
    if (!playerLed)
        return isLead || commanderMatches;
    return commanderMatches && (isLead || inAcceptedRoster);
}

// Pure match for retiring a single in-flight run task (such as an abandoned loot-ahead order) without
// cancelling unrelated bot tasks.
inline bool MatchesTaskCancel(std::string const& taskBotName, std::string const& taskOrder,
    std::string const& wantBotName, std::string const& wantOrder)
{
    return !wantBotName.empty() && !wantOrder.empty() && taskBotName == wantBotName && taskOrder == wantOrder;
}

// ---- the answers ----
inline std::string NotFoundText(uint32_t entry)
{
    return "No spawned game object or corpse of entry " + std::to_string(entry) + " lies within " + std::to_string(int(kEntrySearchYd)) + " yd of the plan's point.";
}
}
}
}
