// The game-free half of the module's B2 order surface (TBF-B2, SPEC-forever-lua-bot-api.md sections 3, 5 and 7): the verb table that
// maps every order a Lua script may give to the module entry point that runs it, the argument shapes the entry points cannot check
// themselves (a guid text, a point, a run step, the pull option), which routes answer synchronously (seq 0), and the outcome text the
// engine's outcomes(seqs) reads back.
//
// One route = one entry point, and it is the SAME one the server console's `.tb`/`.bot` command for that verb uses:
//   Queue            h3::QueueOrder        (the `.tb order` queue: the bot runs it at its next engine tick)
//   Interrupt        tactics::PickInterruptBot + h3::QueueOrder, with the `.tb order interrupt` checks
//   CrowdControl     h8::ApplyCcOrder      (`.tb cc`)
//   CrowdControlClear h8::ClearCcOrder
//   Place            place::HandleChat     (`.tb cmd place|rally|fallback`, the chat form)
//   RunStart         run::FindPlan + run::StartRun    (`.tb run start`)
//   RunStop          run::Find + run::StopRun         (`.tb run stop`)
//   RunPause         run::Find + run::PauseRun        (`.tb run pause`)
//   RunResume        run::Find + run::ResumeRun       (`.tb run resume`)
// Nothing here reads the world: the provider (TbLuaBots.cpp) resolves the bot, the member, the unit, the player and the party
// leader and calls the entry point; forever/tools/test_lua_bots_orders_check.cpp drives this header directly.
#pragma once

#include "ai/playerbot/PullOpeningPolicy.h"
#include "TbTacticsPure.h"
#include "run/TbRunOrdersPure.h"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace luabots
{
// Where one verb goes. The provider has one branch per route; the engine's OrderVerdict answers a synchronous route (seq 0)
// and a queued one (the queue's sequence number).
enum class OrderRoute : uint8_t
{
    Queue = 0,          // h3::QueueOrder
    Interrupt,          // tactics::PickInterruptBot + h3::QueueOrder
    CrowdControl,       // h8::ApplyCcOrder
    CrowdControlClear,  // h8::ClearCcOrder
    Place,              // place::HandleChat
    RunStart,           // run::FindPlan + run::StartRun
    RunStop,            // run::Find + run::StopRun
    RunPause,           // run::Find + run::PauseRun
    RunResume,          // run::Find + run::ResumeRun
    Unknown             // not a verb a script may give (`unknown-verb`)
};

struct VerbRow
{
    char const* verb;
    OrderRoute route;
};

// The whole B2 verb table (the spec's "B2" row, in its order) and the two party-level globals' verbs. `co`/`nc`, the trade
// verbs, `move-direct`/`pullback`/`focus`/`rest` (the run executor's own) and `end` are NOT here: a script cannot give them.
inline std::vector<VerbRow> const& VerbTable()
{
    static std::vector<VerbRow> const table = {
        {"follow", OrderRoute::Queue},      {"stay", OrderRoute::Queue},       {"come", OrderRoute::Queue},
        {"attack", OrderRoute::Queue},      {"pull", OrderRoute::Queue},       {"endpull", OrderRoute::Queue},
        {"hold", OrderRoute::Queue},        {"free", OrderRoute::Queue},       {"assist", OrderRoute::Queue},
        {"release", OrderRoute::Queue},     {"stop", OrderRoute::Queue},       {"flee", OrderRoute::Queue},
        {"guard", OrderRoute::Queue},       {"stance", OrderRoute::Queue},     {"engage", OrderRoute::Queue},
        {"rebuff", OrderRoute::Queue},      {"aoe", OrderRoute::Queue},        {"autocc", OrderRoute::Queue},
        {"sap", OrderRoute::Queue},         {"loot", OrderRoute::Queue},       {"corpserun", OrderRoute::Queue},
        {"interrupt", OrderRoute::Interrupt},
        {"cc", OrderRoute::CrowdControl},   {"cc-clear", OrderRoute::CrowdControlClear},
        {"place", OrderRoute::Place},
        {"startrun", OrderRoute::RunStart}, {"stoprun", OrderRoute::RunStop},
        {"pauserun", OrderRoute::RunPause}, {"resumerun", OrderRoute::RunResume},
    };
    return table;
}

inline OrderRoute RouteOf(std::string const& verb)
{
    for (VerbRow const& row : VerbTable())
        if (verb == row.verb)
            return row.route;
    return OrderRoute::Unknown;
}

// A synchronous route runs inside submit() and answers seq 0 (ORDER_GIVEN/DONE at once, or the refusal); a queued route
// answers the queue's sequence number and its outcome later.
inline bool IsSynchronous(OrderRoute route)
{
    return route == OrderRoute::CrowdControl || route == OrderRoute::CrowdControlClear || route == OrderRoute::Place ||
        route == OrderRoute::RunStart || route == OrderRoute::RunStop || route == OrderRoute::RunPause ||
        route == OrderRoute::RunResume;
}

// A guid the engine hands over: 16 bytes as 32 hex digits (h3::GuidText's text), an optional 0x prefix, never the empty guid.
// The module's own parser is h3::ParseGuidText; this is the same rule, so a shape refusal is decided before the world is read.
inline bool IsGuidText(std::string const& text)
{
    size_t start = 0;
    if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
        start = 2;
    if (text.size() - start != 32)
        return false;
    bool any = false;
    for (size_t i = start; i < text.size(); ++i)
    {
        char const c = text[i];
        bool const hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex)
            return false;
        any = any || c != '0';
    }
    return any;
}

// `come`'s point: "x,y,z" exactly as the engine writes it (three decimal fractions, %.3f), and finite. No spaces, no fourth
// field: a text this parser refuses would otherwise reach the world as a point at 0,0,0.
inline bool ParsePoint(std::string const& text, float& x, float& y, float& z)
{
    float values[3] = { 0.0f, 0.0f, 0.0f };
    size_t pos = 0;
    for (int field = 0; field < 3; ++field)
    {
        if (field > 0)
        {
            if (pos >= text.size() || text[pos] != ',')
                return false;
            ++pos;
        }
        size_t const start = pos;
        bool digits = false;
        while (pos < text.size() && ((text[pos] >= '0' && text[pos] <= '9') || text[pos] == '.' || text[pos] == '-' || text[pos] == '+'))
        {
            digits = digits || (text[pos] >= '0' && text[pos] <= '9');
            ++pos;
        }
        if (!digits)
            return false;
        std::string const field_text = text.substr(start, pos - start);
        char* end = nullptr;
        float const value = std::strtof(field_text.c_str(), &end);
        if (end == nullptr || *end != '\0' || value != value || value > 1.0e7f || value < -1.0e7f)
            return false;
        values[field] = value;
    }
    if (pos != text.size())
        return false;
    x = values[0];
    y = values[1];
    z = values[2];
    return true;
}

// `startrun`'s optional step: the request's words hold one decimal index or nothing (the engine sends `std::to_string(fromStep)`).
inline bool ParseStep(std::vector<std::string> const& words, uint32_t& step, bool& present)
{
    present = false;
    step = 0;
    if (words.size() > 1)
        return false;
    if (words.empty())
        return true;
    std::string const& text = words[0];
    if (text.empty() || text.size() > 9)
        return false;
    uint32_t value = 0;
    for (char const c : text)
    {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + uint32_t(c - '0');
    }
    present = true;
    step = value;
    return true;
}

// `place`'s chat text: the words joined by one space, as the chat hook hands them to place::HandleChat.
inline std::string JoinWords(std::vector<std::string> const& words)
{
    std::string text;
    for (size_t i = 0; i < words.size(); ++i)
        text += (i ? " " : "") + words[i];
    return text;
}

// One request's plan, as far as the module can decide it without the world.
struct OrderPlan
{
    OrderRoute route = OrderRoute::Unknown;
    std::string refusalCode;      // "" = the shape is usable; else "unknown-verb" or "bad-argument"
    std::string refusalMessage;
    std::string arg;              // what the entry point takes: pull's canonical option, stance's canonical word, place's text; else the request's arg
    float x = 0.0f, y = 0.0f, z = 0.0f;   // come
    bool hasPoint = false;
    uint32_t fromStep = 0;        // startrun
    bool hasFromStep = false;
};

inline OrderPlan Refuse(OrderPlan& out, char const* code, std::string message)
{
    out.refusalCode = code;
    out.refusalMessage = std::move(message);
    return out;
}

// The verb table's own checks plus the argument shapes the entry points take as plain data. The entry point still answers
// everything about the world (unknown bot, no engine, target-not-found, not-in-group, queue-full, the run's own codes).
inline OrderPlan PlanOrder(std::string const& verb, std::string const& arg, std::vector<std::string> const& words)
{
    OrderPlan out;
    out.route = RouteOf(verb);
    out.arg = arg;
    switch (out.route)
    {
    case OrderRoute::Unknown:
        return Refuse(out, "unknown-verb", verb);
    case OrderRoute::Queue:
        if ((verb == "attack" || verb == "pull" || verb == "assist") && !IsGuidText(arg))
            return Refuse(out, "bad-argument", verb + ": a member or target guid (32 hex digits)");
        if (verb == "follow" && !arg.empty() && !IsGuidText(arg))
            return Refuse(out, "bad-argument", "follow: a member guid (32 hex digits) or no member");
        if (verb == "come")
        {
            if (!ParsePoint(arg, out.x, out.y, out.z))
                return Refuse(out, "bad-argument", "come: x,y,z");
            out.hasPoint = true;
            out.arg.clear();
        }
        else if (verb == "pull")
        {
            ai::PullOrderOption option;
            // `stand` is a pullback's word: a plain pull walks in, so it refuses it.
            if (!ai::ParsePullOrderOption(JoinWords(words), option) || option.stationary)
                return Refuse(out, "bad-argument", "pull <target> [seconds 0-60] [ranged|body]");
            out.arg = run::orders::PullOptionText(option);
        }
        else if (verb == "stance")
        {
            std::string word;
            if (!tactics::NormaliseStance(arg, word))
                return Refuse(out, "bad-argument", "stance <near|tank|turnback|turn|behind>");
            out.arg = word;
        }
        else if (verb == "engage")
        {
            unsigned seconds = 0;
            if (!tactics::ParseEngageSeconds(arg, seconds))
                return Refuse(out, "bad-argument", "engage [seconds 0-60]");
        }
        else if (verb == "aoe" || verb == "autocc" || verb == "sap" || verb == "loot")
        {
            bool ok = false;
            tactics::ToggleOp const op = tactics::ParseToggle(arg, ok);
            if (!ok || op == tactics::ToggleOp::Status)
                return Refuse(out, "bad-argument", verb + " <on|off>");
        }
        return out;
    case OrderRoute::Interrupt:
        if (!IsGuidText(arg))
            return Refuse(out, "bad-argument", "interrupt: a target guid (32 hex digits)");
        if (words.empty())
            return Refuse(out, "bad-argument", "interrupt: at least one candidate bot");
        for (std::string const& candidate : words)
            if (!IsGuidText(candidate))
                return Refuse(out, "bad-argument", "interrupt: every candidate is a bot guid (32 hex digits)");
        return out;
    case OrderRoute::CrowdControl:
        if (!IsGuidText(arg))
            return Refuse(out, "bad-argument", "crowd control: a target guid (32 hex digits)");
        if (words.empty() || words.size() > 2)
            return Refuse(out, "bad-argument", "crowd control: <mark> [family]");
        return out;
    case OrderRoute::CrowdControlClear:
        return out;
    case OrderRoute::Place:
        if (words.empty())
            return Refuse(out, "bad-argument", "place: the words are required");
        out.arg = JoinWords(words);
        return out;
    case OrderRoute::RunStart:
        if (!ParseStep(words, out.fromStep, out.hasFromStep))
            return Refuse(out, "bad-argument", "startrun: fromStep is a plan step index");
        if (arg.empty())
            return Refuse(out, "bad-argument", "startrun: a plan name is required");
        return out;
    case OrderRoute::RunStop:
    case OrderRoute::RunPause:
    case OrderRoute::RunResume:
        return out;
    }
    return out;
}

// The outcomes(seqs) text of one order: "" while it runs (an unknown seq, `queued`, `pending:interrupt`), `ok` finished,
// `fail:<code>[ msg]` failed. The engine reads anything else as still running and ends the ticket as `lost` after 30 s.
// TBF's own result texts already have this shape; a follow/stay/hold/guard order's `ok` is written when the bot APPLIED it (the
// queue's executor answers ok at the tick that applies the order, not when the order later stops), so a long order is "done"
// inside the deadline.
inline std::string OutcomeText(bool known, std::string const& result)
{
    if (!known)
        return std::string();
    if (result == "ok")
        return "ok";
    if (result.compare(0, 5, "fail:") == 0)
        return result;
    return std::string();
}

// ---- `.tb run pause|resume`: the route names the operation, and the operation names the policy call ----
// The provider used to write the pause/resume choice as a boolean at its call site: swapping the two branches there turned `.tb run pause` into a
// resume, and no source test of the labels could see it. The decision lives here instead, and ApplyRunState takes the two policy calls, so the
// provider has no branch of its own to swap.
enum class RunStateOp : uint8_t
{
    Pause = 0,
    Resume = 1
};

// False for every route that is not a state verb (the caller refuses it rather than guessing an operation).
inline bool RunStateOpFor(OrderRoute route, RunStateOp& op)
{
    if (route == OrderRoute::RunPause)
    {
        op = RunStateOp::Pause;
        return true;
    }
    if (route == OrderRoute::RunResume)
    {
        op = RunStateOp::Resume;
        return true;
    }
    return false;
}

// The one state call of an operation. The policy calls are passed in, so the mapping op -> call is what the tests drive (a fake that counts its
// two calls) and what the provider uses (run::PauseRun, run::ResumeRun).
template <class Rec, class PauseFn, class ResumeFn>
auto ApplyRunState(RunStateOp op, Rec& rec, uint32_t nowMs, PauseFn pauseFn, ResumeFn resumeFn) -> decltype(pauseFn(rec, nowMs))
{
    return op == RunStateOp::Pause ? pauseFn(rec, nowMs) : resumeFn(rec, nowMs);
}

// `.tb run stop` writes its own note when the command gives no reason (`by .tb run stop`); a script's stop names the script, never an empty note
// (the run's report reads it back, and a stop with no reason reads as if nobody stopped the run).
inline std::string ScriptStopReason(std::string const& reason)
{
    return reason.empty() ? std::string("by script") : reason;
}

// ---- interrupt tickets: one terminal word per sequence, published by that sequence ----
// `result` is an interrupt attempt's word from the retry loop: `pending:interrupt` while the bot keeps trying, `ok` when the cast was requested,
// `fail:<code>` when the target left, stopped casting or the window ran out. Only the ends are published (the pending word is already in the
// ring from the tick that queued the attempt), and they are published by the interrupt's OWN sequence, whatever order the bot has taken since.
inline bool PublishesInterruptTerminal(std::string const& result)
{
    return result == "ok" || result.compare(0, 5, "fail:") == 0;
}

// The terminal word of an interrupt that is dropped before it ends by itself: a newer interrupt of the same bot supersedes it, any other order of
// the bot cancels it. Both are failures of the drop, not of the spell, and they name which.
inline std::string DroppedInterruptResult(bool superseded)
{
    return superseded ? "fail:superseded" : "fail:cancelled";
}

struct OutcomePush
{
    uint32_t seq;
    std::string word;
};

// What one dequeued order publishes about the bot's pending interrupt: exactly one terminal word for the pending sequence, when one is pending
// (0 = none). The caller reads the pending sequence before it drops it.
inline void InterruptDropPushes(std::string const& orderVerb, uint32_t pendingSeq, std::vector<OutcomePush>& out)
{
    if (pendingSeq)
        out.push_back({ pendingSeq, DroppedInterruptResult(orderVerb == "interrupt") });
}

// ---- a follow/assist member: the `.tb order` party rule, game-free ----
// The named character must exist, be in the world, be a member of the bot's own party, and not be the bot itself. `memberOf` (TbLuaBots.cpp)
// resolves the three world facts and asks this, so the rule is tested without a world.
inline bool MemberEligible(bool found, bool inWorld, bool inGroup, bool self)
{
    return found && inWorld && inGroup && !self;
}
}  // namespace luabots
}  // namespace TortoiseBots
