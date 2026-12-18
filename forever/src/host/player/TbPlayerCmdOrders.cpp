// The player commander's orders (TBF #300 round R2): `.bot cmd <order>`. The command is `.tb cmd`'s own body run unchanged over a
// capture handler bound to the caller's session — one validator, one executor, one card log — and the captured grammar-v2 reply is
// read back by the pure ReadCmdReply (host/player/TbPlayerCommanderPure.h) into the one Outcome builder (Emit) every `.bot`
// commander answer uses. What a player may order, whether the card's shape allows it, and who owns the bots are the shared rules:
// IsPlayerCmdVerb, JudgeOrder and OrderAllowed(Gates()).
#include "host/player/TbPlayerCommander.h"
#include "host/player/TbPlayerCommanderPure.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "Chat.h"
#include "ObjectAccessor.h"
#include "ObjectGuid.h"
#include "Player.h"

#include "host/TbH3.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/cmd/TbCmdOrders.h"
#include "host/cmd/TbPlace.h"
#include "host/player/TbPlayerCmd.h"

#include <chrono>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace player
{
namespace cmdr
{
namespace
{
// The `.tb cmd` reply is grammar v2 written for a chat handler. This capture carries the caller's session, so h3::SenderPlayer is
// the caller and every check inside HandleCmd (CheckBotAccess, the place access check, the run's outside-order rule, the card log
// NoteRunOrder) runs as written.
class SessionCapture final : public ChatHandler
{
public:
    explicit SessionCapture(WorldSession* session) : ChatHandler(session) { }

    void SendSysMessage(std::string_view text, bool /*escapeCharacters*/) override
    {
        lines.emplace_back(text);
    }

    std::vector<std::string> lines;
};

// Short refusals: the order list is a help line of its own, so a refusal stays one readable line and points at it.
std::string UsageText()
{
    return ".bot cmd <order> [arguments] - the orders: " + PlayerCmdVerbList();
}

std::string NotAnOrderText(std::string const& verb)
{
    return verb + " is not a .bot cmd order; .bot help lists the orders";
}

std::string NotAPlayerOrderText(std::string const& verb)
{
    return verb + " is not a player order; .bot help lists the orders";
}

std::string OrderText(std::vector<std::string> const& words)
{
    std::string order;
    for (std::size_t i = 0; i < words.size(); ++i)
        order += (i ? " " : "") + words[i];
    return order;
}

std::unordered_map<std::uint64_t, OrderRateBucket>& OrderBuckets()
{
    static std::unordered_map<std::uint64_t, OrderRateBucket> buckets;
    return buckets;
}

CommanderTickBudgets& TickBudgets()
{
    static CommanderTickBudgets budgets;
    return budgets;
}

std::uint64_t NowOrderMs()
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The per-player ingress bucket, read once the word is known to be an order (the per-commander tick budget is read later, after
// the permission checks). Both transports come through RunOrder, so chat and the addon share the one bucket.
bool RateAllowsOrder(Player* player, std::string const& verb)
{
    std::uint64_t const nowMs = NowOrderMs();
    std::uint64_t const key = player->GetGUID().GetCounter();
    auto& buckets = OrderBuckets();
    for (auto it = buckets.begin(); it != buckets.end();)
    {
        if (it->first != key && it->second.Idle(nowMs))
            it = buckets.erase(it);
        else
            ++it;
    }
    bool const rateOk = buckets[key].Take(nowMs);
    OrderBudgetVerdict const verdict = JudgeOrderBudget(rateOk, true);
    if (!verdict.allowed)
    {
        Emit(player, Refused("cmd " + verb, verdict.code, verdict.text));
        return false;
    }
    return true;
}

void RunOrder(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    h3::Words const args = h3::Split(tail);
    bool const hasToken = OrderHasToken(args.w) || args.badToken || !args.token.empty();
    if (hasToken)
    {
        Emit(player, Refused("cmd", "usage", "tokens are for .tb"));
        return;
    }

    std::string const verb = CmdVerbOf(args.w);
    if (verb.empty())
    {
        Emit(player, Refused("cmd", "usage", UsageText()));
        return;
    }
    if (!IsPlayerCmdVerb(verb))
    {
        // A word of the GameMaster's or the run leader's surface answers `unsupported`; a made-up word `unknown-verb`. Both
        // answer, and both answer before the rate bucket: a refused word runs nothing, so it can never be dropped by it.
        Emit(player, IsNonPlayerCmdWord(verb) ? Refused("cmd", "unsupported", NotAPlayerOrderText(verb))
                                             : Refused("cmd", "unknown-verb", NotAnOrderText(verb)));
        return;
    }
    if (CmdNamesCursor(args.w, verb))
    {
        Emit(player, Refused("cmd " + verb, "unsupported",
            "the cursor anchor is not part of .bot cmd; place with here, target, tank or at:<x>,<y>[,<z>]"));
        return;
    }
    // The bucket is read once the word is a real order: a refused word sends its one line whatever the bucket says.
    if (!RateAllowsOrder(player, verb))
        return;

    OrderFacts facts;
    facts.gates = Gates();
    facts.verb = verb;
    facts.callerInBg = InBattleground(player);
    ObjectGuid lead;
    std::vector<ObjectGuid> members;
    if (cmd::ResolveBinding(player->GetGUID(), lead, members))
    {
        RC::BindingKind kind = RC::BindingKind::Remote;
        if (cmd::BindingKindOf(player->GetGUID(), kind))
        {
            facts.bound = true;
            facts.kind = kind;
            // The lead first, then the bound members in the table's order: the owner rule names the bot it refuses.
            std::vector<ObjectGuid> ordered;
            ordered.push_back(lead);
            for (ObjectGuid guid : members)
                if (guid != lead)
                    ordered.push_back(guid);
            for (ObjectGuid guid : ordered)
            {
                Player* bot = ObjectAccessor::FindPlayer(guid);
                if (!bot || !bot->IsInWorld())
                    continue;
                Member member;
                member.name = bot->GetName();
                member.verdict = Decide(caller, FactsOf(player, bot, scope), Tier::Owner);
                member.hireOfCaller = HiredByCaller(player, bot);
                member.fillOfCaller = FilledByCaller(player, bot);
                facts.members.push_back(std::move(member));
            }
        }
    }

    OrderDecision const decision = JudgeOrder(facts);
    if (decision.refusal != OrderRefusal::None)
    {
        Emit(player, Refused("cmd " + verb, decision.code, decision.text));
        return;
    }

    std::uint64_t const commanderKey = player->GetGUID().GetCounter();
    if (!TickBudgets().TryBegin(commanderKey))
    {
        OrderBudgetVerdict const verdict = JudgeOrderBudget(true, false);
        Emit(player, Refused("cmd " + verb, verdict.code, verdict.text));
        return;
    }

    // The order is the commander's later command, and it ends a cursor placement a chat `place` left pending (30 s): answer that
    // on the caller's own chat first, so the player reads it and the capture holds only the order's own reply.
    ChatHandler pending(player->GetSession());
    place::CancelPending(player->GetGUID(), &pending);

    std::string const order = OrderText(args.w);
    SessionCapture capture(player->GetSession());
    Trinity::ChatCommands::Tail handleTail;
    handleTail = std::string_view(order);
    auto const started = std::chrono::steady_clock::now();
    cmd::HandleCmd(&capture, handleTail);
    auto const elapsedUs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - started).count());
    TickBudgets().RecordWork(commanderKey, elapsedUs);

    CmdOutcome const reply = ReadCmdReply(capture.lines);
    Outcome outcome;
    outcome.intent = "cmd " + verb;
    // The task handler's live lines (TBM:ACTION_TARGET/ACTION_PENDING) go out
    // verbatim before the result ACK/ERR, as TB's commander sends them.
    for (std::string const& line : reply.wire)
        outcome.lines.push_back(line);
    if (!reply.ok)
    {
        outcome.ok = false;
        outcome.code = reply.code.empty() ? std::string("failed") : reply.code;
        outcome.message = reply.message.empty() ? std::string("the order was refused") : reply.message;
    }
    else
    {
        outcome.scope = reply.scope;
        outcome.count = reply.count;
        outcome.detail = reply.result;
        outcome.lines.push_back(CmdOkLine(verb, reply));
    }
    for (std::string const& line : reply.lines)
        outcome.lines.push_back(line);
    Emit(player, outcome);
}
} // namespace

void ResetOrderTickBudget()
{
    TickBudgets().Reset();
}

void ForgetOrderBudget(std::uint64_t guidCounter)
{
    OrderBuckets().erase(guidCounter);
    TickBudgets().Forget(guidCounter);
}

bool HandleCmdOrder(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    if (!player)
        return false;
    RunOrder(player, caller, scope, tail);
    return true;
}
}
}
}

#else   // no engine: `.bot` stays the core's, and nothing of the order surface exists

namespace TortoiseBots
{
namespace player
{
namespace cmdr
{
void ResetOrderTickBudget() { }
void ForgetOrderBudget(std::uint64_t) { }
bool HandleCmdOrder(Player*, Caller const&, OwnerScope const&, std::string_view) { return false; }
}
}
}

#endif
