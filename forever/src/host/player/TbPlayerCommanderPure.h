// The player commander rule (TBF #300, round R1: `.bot commander bind|unbind|status`): which bots one binding may take,
// in which shape, and which refusal is answered first. Plain data and the standard library only; tested standalone by
// forever/tools/test_player_commander.cpp. The host half that reads the live objects is TbPlayerCommander.cpp.
//
// One bind is judged in a fixed order (the refusals below), so a player gets the reason that matters first: a typed word
// beats a switch, the switch beats the world, and the caller's own binding beats the party it points at.
#pragma once

#include "host/player/TbPlayerAuthPure.h"
#include "runtime/RemoteCommanderPolicy.h"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace player
{
namespace cmdr
{
namespace RC = ::TortoiseBots::RemoteCommander;

// A commanded party is a party: five characters; the Remote shape needs the lead and at least one more.
constexpr std::size_t kMaxParty = RC::kMaxGroupSize;
constexpr std::size_t kMinRemoteParty = 2;

// BindRefusal::NotOwned and BindRefusal::Foreign are the two answers whose code and text come from the member that caused
// them; every other value has one fixed word.
enum class BindRefusal : uint8_t
{
    None,
    Usage,
    Unsupported,
    Disabled,
    Battleground,
    AlreadyBound,
    NotFound,
    NotABot,
    NotGrouped,
    Raid,
    InParty,
    NotInParty,
    NotLeader,
    PlayerInParty,
    UnnamedBot,
    NotOwned,
    HireEnding,
    HireOutOfParty,
    FillOutOfParty,
    Foreign,
};

// One bot the bind would take under command, the lead first. `verdict` is player::Decide's answer for the caller's owner
// tier; `hireOfCaller` says the hire ledger records the caller as this bot's hirer (a hire account is not the caller's
// Battle.net account, so Decide answers not-yours for it; the in-party shape is the only one that takes a hire);
// `pendingDismissal` says that hire's end is already queued (it was removed from its group and has not been deleted yet);
// `foreign` is h3::CheckBotAccess refusing the bot (another commander binds it, or another player leads its party), with
// the code that check answered; `fillOfCaller` says the Group Finder fill still claims the bot for the caller's entry.
struct Member
{
    std::string name;
    Verdict verdict = Verdict::Allowed;
    bool hireOfCaller = false;
    bool pendingDismissal = false;
    bool foreign = false;
    std::string foreignCode;
    bool fillOfCaller = false;
};

struct BindFacts
{
    RC::FeatureGates gates;
    bool inPartyWord = false;                  // the trailing `inparty`
    bool partyWord = false;                    // `bind party [<LeadBot>]`: the caller's whole party, inPartyWord set too
    bool raidWord = false;                     // the trailing `raid`
    std::string leadName;
    std::size_t nameCount = 0;                 // the lead plus every named bot
    bool callerInBg = false;
    bool leadFound = false;
    bool leadIsBot = false;
    bool leadInBg = false;
    bool leadGrouped = false;
    bool leadLeadsParty = false;
    bool partyIsRaid = false;
    std::size_t partySize = 0;
    bool callerInLeadParty = false;
    bool callerLeadsParty = false;
    bool otherPlayerInRemoteParty = false;     // a real player other than the caller (a Remote party has no caller in it)
    bool unnamedBotInParty = false;            // InParty: a bot of the party the bind did not name
    std::string namedNotInParty;               // the first named bot that is not in the lead's party
    bool callerAlreadyBound = false;
    std::vector<Member> members;               // the lead first; host bots only
};

struct BindDecision
{
    BindRefusal refusal = BindRefusal::None;
    std::string code;   // "" when bound
    std::string text;   // player words, never an account
    std::string name;   // the bot a member refusal is about, else ""
};

// A member passes the owner row when Decide allows it, or when the caller hired it or the Group Finder fill placed it for
// the caller's party: the recorded hirer or fill claim is the caller's, so the binding takes the bot as it takes an owned
// character. Only the not-yours row is covered; an in-run or non-bot bot keeps Decide's own refusal.
inline bool MemberOwned(Member const& member)
{
    if (member.verdict == Verdict::Allowed)
        return true;
    return (member.hireOfCaller || member.fillOfCaller) && member.verdict == Verdict::NotYours;
}

// The first member the owner rule refuses, the lead included.
inline Member const* FirstNotOwned(BindFacts const& facts)
{
    for (std::size_t i = 0; i < facts.members.size(); ++i)
        if (!MemberOwned(facts.members[i]))
            return &facts.members[i];
    return nullptr;
}

// The first companion the caller hired whose end is already queued: it was removed from its group (kicked, regrouped after a
// removal) and the dismissal drain, which re-reads the hire record rather than the group, deletes it on a later tick whatever
// party it stands in then. A bind taken now would be followed by that deletion, so it is refused in both shapes.
inline Member const* FirstEndingHire(BindFacts const& facts)
{
    for (std::size_t i = 0; i < facts.members.size(); ++i)
        if (facts.members[i].hireOfCaller && facts.members[i].pendingDismissal)
            return &facts.members[i];
    return nullptr;
}

// The first companion the caller hired in a Remote bind. A Remote party is made by leaving the lead's party, and the hire
// lifecycle reads that departure as a dismissal (the companion is logged off and its character deleted), so a hire is taken
// only in the in-party shape, where the caller stays in the party.
inline Member const* FirstHireOutOfParty(BindFacts const& facts)
{
    if (facts.inPartyWord)
        return nullptr;
    for (std::size_t i = 0; i < facts.members.size(); ++i)
        if (facts.members[i].hireOfCaller)
            return &facts.members[i];
    return nullptr;
}

// The first bot the caller's Group Finder fill placed in a Remote bind. Leaving the party ends the fill and the fill lets
// its bots go, so a fill bot is taken only in the in-party shape, where the caller stays in the party.
inline Member const* FirstFillOutOfParty(BindFacts const& facts)
{
    if (facts.inPartyWord)
        return nullptr;
    for (std::size_t i = 0; i < facts.members.size(); ++i)
        if (facts.members[i].fillOfCaller)
            return &facts.members[i];
    return nullptr;
}

// The first member the ownership guard refuses (another commander's bot, or another player's party).
inline Member const* FirstForeign(BindFacts const& facts)
{
    for (std::size_t i = 0; i < facts.members.size(); ++i)
        if (facts.members[i].foreign)
            return &facts.members[i];
    return nullptr;
}

// Every member, the lead included, passes the owner tier.
inline bool OwnerOfAll(BindFacts const& facts)
{
    return FirstNotOwned(facts) == nullptr;
}

inline std::string MemberRefusalText(Member const& member)
{
    switch (member.verdict)
    {
        case Verdict::Allowed: break;
        case Verdict::NotABot: return member.name + " is not a bot of this server.";
        case Verdict::NotYours: return member.name + " is not one of your characters.";
        case Verdict::InRun:
            return member.name + " is in a running dungeon run (a GameMaster pauses it with .tb run pause).";
    }
    return std::string();
}

// The bind's decision: the FIRST refusal in the order the notes file and the docs list, with its code and text.
// `bind party [<LeadBot>]`: the bots of the caller's party in the group's order, and which one leads. `canTank` is a class
// that can lead a run (warrior, druid, paladin) that the AI counts as a tank.
struct LeadCandidate
{
    std::string name;
    bool canTank = false;
    bool online = true;        // a bot of the party out of the world is never bound, and naming it says so
};

struct LeadPick
{
    std::size_t index = 0;     // into the candidates, when code is empty
    std::string code;          // "" when picked; else no-bots not-in-party party-lead-offline party-no-tank party-tanks
    std::string text;
};

constexpr char const* kPartyBindHint = "Name the lead: .bot commander bind party <Bot>";

// The named bot when one is named; else the one bot that can tank. The lead is the run's tank, so with none or several it
// is never guessed.
inline LeadPick PickPartyLead(std::vector<LeadCandidate> const& bots, std::string const& named)
{
    LeadPick pick;
    bool anyOnline = false;
    for (LeadCandidate const& bot : bots)
        anyOnline = anyOnline || bot.online;
    if (!anyOnline)
    {
        pick.code = "no-bots";
        pick.text = "Your party holds no bot: group with your bots, or hire them, first.";
        return pick;
    }
    if (!named.empty())
    {
        std::string const wanted = LowerWord(named);
        for (std::size_t i = 0; i < bots.size(); ++i)
            if (LowerWord(bots[i].name) == wanted)
            {
                if (!bots[i].online)
                {
                    pick.code = "party-lead-offline";
                    pick.text = bots[i].name + " is in your party but not in the world: bring it back, or name another lead.";
                    return pick;
                }
                pick.index = i;
                return pick;
            }
        pick.code = "not-in-party";
        pick.text = named + " is not a bot of your party.";
        return pick;
    }
    std::vector<std::size_t> tanks;
    for (std::size_t i = 0; i < bots.size(); ++i)
        if (bots[i].online && bots[i].canTank)
            tanks.push_back(i);
    if (tanks.size() == 1)
    {
        pick.index = tanks.front();
        return pick;
    }
    if (tanks.empty())
    {
        pick.code = "party-no-tank";
        pick.text = std::string("No bot of your party can tank a run (the class and role a run start makes its tank). ") +
            kPartyBindHint;
        return pick;
    }
    std::string names;
    for (std::size_t i = 0; i < tanks.size(); ++i)
        names += (i == 0 ? "" : i + 1 == tanks.size() ? " and " : ", ") + bots[tanks[i]].name;
    pick.code = "party-tanks";     // two or more: the text names them all
    pick.text = names + " can all tank. " + kPartyBindHint;
    if (tanks.size() == 2)
        pick.text = names + " can both tank. " + kPartyBindHint;
    return pick;
}

inline BindDecision JudgeBind(BindFacts const& facts)
{
    auto fixed = [](BindRefusal refusal, char const* code, std::string text)
    {
        BindDecision decision;
        decision.refusal = refusal;
        decision.code = code;
        decision.text = std::move(text);
        return decision;
    };

    if (facts.nameCount == 0 || facts.nameCount > kMaxParty)
        return fixed(BindRefusal::Usage, "usage", ".bot commander bind party [<LeadBot>] | .bot commander bind <LeadBot> [<Bot> ...] [inparty]");
    if (facts.raidWord)
        return fixed(BindRefusal::Unsupported, "unsupported",
            "the player surface binds a party, not a raid; a GameMaster uses .tb master and .tb layout");
    RC::BindingKind const kind = facts.inPartyWord ? RC::BindingKind::InParty : RC::BindingKind::Remote;
    if (!RC::BindingKindEnabled(kind, facts.gates))
        return fixed(BindRefusal::Disabled, "disabled", facts.inPartyWord
            ? "In-party bindings are off (AiPlayerbot.RemoteCommander = 0 and AiPlayerbot.DungeonSelfClear = 0)."
            : "The remote commander is off (AiPlayerbot.RemoteCommander = 0).");
    if (facts.callerInBg || facts.leadInBg)
        return fixed(BindRefusal::Battleground, "battleground", "A commander binding is not made in a battleground or arena.");
    if (facts.callerAlreadyBound)
        return fixed(BindRefusal::AlreadyBound, "already-bound",
            "You already command a group. Use .bot commander unbind first.");
    if (!facts.leadFound)
        return fixed(BindRefusal::NotFound, "not-found", facts.leadName + " is not in the world.");
    if (!facts.leadIsBot)
        return fixed(BindRefusal::NotABot, "not-a-bot", facts.leadName + " is not a bot of this server.");
    if (!facts.leadGrouped)
        return fixed(BindRefusal::NotGrouped, "not-grouped", facts.leadName + " is not in a party.");
    if (!facts.inPartyWord && facts.partySize < kMinRemoteParty)
        return fixed(BindRefusal::NotGrouped, "not-grouped",
            facts.leadName + " leads a party of one; invite the bots it commands first.");
    if (facts.partyIsRaid || facts.partySize > kMaxParty)
        return fixed(BindRefusal::Raid, "raid",
            "The lead bot's party is a raid, or holds more than five characters; a commanded party is two to five.");
    if (!facts.inPartyWord && facts.callerInLeadParty)
        return fixed(BindRefusal::InParty, "in-party",
            "You are in the lead bot's party. Add inparty, or leave the party first.");
    if (facts.inPartyWord && !facts.callerInLeadParty)
        return fixed(BindRefusal::NotInParty, "not-in-party",
            "With inparty you and the lead bot must be in the same party: invite it first.");
    if (!facts.namedNotInParty.empty())
        return fixed(BindRefusal::NotInParty, "not-in-party", facts.namedNotInParty + " is not in the lead bot's party.");
    // The party form also stands with the lead bot leading: the in-party lifecycle accepts either, and a promote made for an
    // earlier bot-led run must not be undone first.
    if (facts.inPartyWord ? !(facts.callerLeadsParty || (facts.partyWord && facts.leadLeadsParty)) : !facts.leadLeadsParty)
        return fixed(BindRefusal::NotLeader, "not-leader", facts.partyWord
            ? "You or " + facts.leadName + " must lead the party."
            : facts.inPartyWord
            ? "With inparty you must lead the party."
            : facts.leadName + " does not lead its party.");
    if (!facts.inPartyWord && facts.otherPlayerInRemoteParty)
        return fixed(BindRefusal::PlayerInParty, "player-in-party",
            "The lead bot's party holds another player; a commanded party is bots only (add inparty to command your own).");
    if (facts.inPartyWord && facts.unnamedBotInParty)
        return fixed(BindRefusal::UnnamedBot, "unnamed-bot",
            "Your party holds a bot you did not name. Name every bot of the party.");
    if (Member const* member = FirstNotOwned(facts))
    {
        BindDecision decision;
        decision.refusal = BindRefusal::NotOwned;
        decision.code = CodeOf(member->verdict);
        decision.text = MemberRefusalText(*member);
        decision.name = member->name;
        return decision;
    }
    if (Member const* member = FirstEndingHire(facts))
    {
        BindDecision decision;
        decision.refusal = BindRefusal::HireEnding;
        decision.code = "hire-ending";
        decision.text = member->name + " is a companion you hired that is already ending: it is being dismissed and deleted, so it cannot be bound.";
        decision.name = member->name;
        return decision;
    }
    if (Member const* member = FirstHireOutOfParty(facts))
    {
        BindDecision decision;
        decision.refusal = BindRefusal::HireOutOfParty;
        decision.code = "hire-in-party";
        decision.text = member->name + " is a companion you hired: bind it with inparty, because leaving its party ends the hire.";
        decision.name = member->name;
        return decision;
    }
    if (Member const* member = FirstFillOutOfParty(facts))
    {
        BindDecision decision;
        decision.refusal = BindRefusal::FillOutOfParty;
        decision.code = "fill-in-party";
        decision.text = member->name + " is a Group Finder fill bot: bind it with inparty, because leaving the party lets the fill release it.";
        decision.name = member->name;
        return decision;
    }
    if (Member const* member = FirstForeign(facts))
    {
        BindDecision decision;
        decision.refusal = BindRefusal::Foreign;
        decision.code = member->foreignCode.empty() ? "foreign-bot" : member->foreignCode;
        decision.text = member->name + " is already bound to another commander.";
        decision.name = member->name;
        return decision;
    }
    return BindDecision{};
}

inline BindRefusal DecideBind(BindFacts const& facts)
{
    return JudgeBind(facts).refusal;
}

// ---- R2: the order surface (`.bot cmd <order>`) ----

// The order words the player surface takes: `.tb cmd`'s player-safe set and nothing more, after the two-word folds below.
// Anything else is refused, so a future GameMaster-only `.tb cmd` verb never leaks to players (`#` words are refused
// before this by the caller). The list is the one `.bot help` prints, so the two cannot drift apart.
inline std::vector<std::string> const& PlayerCmdVerbs()
{
    static std::vector<std::string> const kVerbs = {
        "move", "walk", "attack", "pull", "pullback", "focus", "cc", "rest", "revive", "stay", "follow", "hold", "stop",
        "flee", "guard", "stance", "engage", "rebuff", "interrupt", "aoe", "autocc", "sap", "corpserun", "loot", "open",
        "use", "gossip", "lootmethod", "state", "place", "rally", "fallback", "back", "resume",
    };
    return kVerbs;
}

inline bool IsPlayerCmdVerb(std::string const& verb)
{
    for (std::string const& known : PlayerCmdVerbs())
        if (verb == known)
            return true;
    return false;
}

// The words that are not player orders but are not made up either: the GameMaster's own `.tb` words a player may have read
// about, and the run leader's in-game words of a dungeon run. They answer `unsupported` (the word exists, this surface does
// not run it); any other word answers `unknown-verb`.
inline bool IsNonPlayerCmdWord(std::string const& verb)
{
    static char const* const kWords[] = { "tele", "summon", "enter", "ritual", "scout", "master", "layout", "plan", "run" };
    for (char const* known : kWords)
        if (verb == known)
            return true;
    return false;
}

// "move, walk, attack, ..." for one help line; empty-safe.
inline std::string PlayerCmdVerbList()
{
    std::string list;
    for (std::string const& verb : PlayerCmdVerbs())
    {
        if (!list.empty())
            list += ", ";
        list += verb;
    }
    return list;
}

// The verb of an order as typed, lower case, with the two-word forms folded so the allowlist sees one word: `auto cc` ->
// `autocc`, `corpse run` -> `corpserun`, `fall back` -> `fallback`. Empty when there is no word.
inline std::string CmdVerbOf(std::vector<std::string> const& words)
{
    if (words.empty())
        return std::string();
    std::string verb = LowerWord(words.front());
    if (words.size() > 1)
    {
        std::string const second = LowerWord(words[1]);
        if ((verb == "auto" && second == "cc") || (verb == "corpse" && second == "run") ||
            (verb == "fall" && second == "back"))
            verb += second;
    }
    return verb;
}

// Tokens are the `.tb` surface's: any word starting with `#` is refused `usage` before anything runs.
inline bool OrderHasToken(std::vector<std::string> const& words)
{
    for (std::string const& word : words)
        if (!word.empty() && word[0] == '#')
            return true;
    return false;
}

// The cursor anchor is not part of the player order surface: its answer arrives later, on the GameMaster surface's pending
// request, so a `place` naming `cursor` is refused `unsupported`; the player places with `here|target|tank|at:<x>,<y>[,<z>]`.
// Another verb's `cursor` word is that verb's business.
inline bool CmdNamesCursor(std::vector<std::string> const& words, std::string const& verb)
{
    if (verb != "place")
        return false;
    for (std::string const& word : words)
        if (LowerWord(word) == "cursor")
            return true;
    return false;
}

enum class OrderRefusal : uint8_t
{
    None,
    Disabled,
    NotBound,
    Battleground,
    NotOwned,
};

// What the host reads of one order: the three switches, the caller's card, the world, and every bot the card commands
// (the lead first, host bots only).
struct OrderFacts
{
    RC::FeatureGates gates;
    bool bound = false;
    RC::BindingKind kind = RC::BindingKind::Remote;
    std::string verb;                        // already folded and lower case
    bool callerInBg = false;
    std::vector<Member> members;             // the lead first
};

struct OrderDecision
{
    OrderRefusal refusal = OrderRefusal::None;
    std::string code;   // "" when allowed
    std::string text;   // player words, never an account
    std::string name;   // the bot a member refusal is about, else ""
};

// The order-time words for a member the owner rule refuses. The run recovery is the player's own (`.bot run pause`), never
// the GameMaster's `.tb run pause`.
inline std::string OrderMemberText(Member const& member)
{
    switch (member.verdict)
    {
        case Verdict::Allowed: break;
        case Verdict::NotABot: return member.name + " is not a bot of this server.";
        case Verdict::NotYours: return member.name + " is not one of your characters.";
        case Verdict::InRun: return member.name + " is in a running dungeon run (pause it with .bot run pause).";
    }
    return std::string();
}

// The player order surface's own off text. The shared OrderOffText promises the run leader's in-game words (`enter`, `summon`),
// which `.bot cmd` does not carry (they are `unknown-verb` here), and names the remote commander for a player-led card whose
// switch is really the self-clear one; this text names the key that blocks the order and offers no word the allowlist refuses.
inline std::string PlayerOrderOffText(RC::BindingKind kind, RC::FeatureGates const& gates)
{
    switch (kind)
    {
        case RC::BindingKind::Remote:
            return "The remote commander is off (AiPlayerbot.RemoteCommander = 0).";
        case RC::BindingKind::InParty:
            return "With AiPlayerbot.RemoteCommander = 0 an in-party binding takes no .bot cmd orders; a GameMaster gives them "
                "with .tb cmd, or set AiPlayerbot.RemoteCommander = 1.";
        case RC::BindingKind::PlayerLed:
            if (!gates.dungeonSelfClear)
                return "Player-led groups are off (AiPlayerbot.DungeonSelfClear = 0).";
            return "With AiPlayerbot.RemoteCommander = 0 a player-led group takes no .bot cmd orders; the run leader's own "
                "orders still work.";
        case RC::BindingKind::System:
            return "Only the run leader orders a server-owned party.";
    }
    return "Orders are off.";
}

// The order's decision, in the order the docs print it: the surface switch, the caller's card, the card's own switch, the
// battleground, then every member (the lead included) under the owner rule, a hire or fill bot of the caller counting as
// its own.
inline OrderDecision JudgeOrder(OrderFacts const& facts)
{
    auto fixed = [](OrderRefusal refusal, char const* code, std::string text)
    {
        OrderDecision decision;
        decision.refusal = refusal;
        decision.code = code;
        decision.text = std::move(text);
        return decision;
    };

    if (!RC::CommanderSurfaceOn(facts.gates))
        return fixed(OrderRefusal::Disabled, "disabled",
            "The player commander is off (AiPlayerbot.RemoteCommander = 0 and AiPlayerbot.DungeonSelfClear = 0).");
    if (!facts.bound)
        return fixed(OrderRefusal::NotBound, "not-bound",
            "You command no group; use .bot commander bind <LeadBot> [<Bot> ...] [inparty]");
    if (!RC::OrderAllowed(facts.kind, facts.gates, false, facts.verb))
        return fixed(OrderRefusal::Disabled, "disabled", PlayerOrderOffText(facts.kind, facts.gates));
    if (facts.callerInBg)
        return fixed(OrderRefusal::Battleground, "battleground", "Orders are not given from a battleground or arena.");
    for (Member const& member : facts.members)
        if (!MemberOwned(member))
        {
            OrderDecision decision;
            decision.refusal = OrderRefusal::NotOwned;
            decision.code = CodeOf(member.verdict);
            decision.text = OrderMemberText(member);
            decision.name = member.name;
            return decision;
        }
    return OrderDecision{};
}

inline OrderRefusal DecideOrder(OrderFacts const& facts)
{
    return JudgeOrder(facts).refusal;
}

// ---- R3: the player's run surface (`.bot run`) ----

// The verbs `.bot run` takes. The binding's lead bot is the run's leader, so the GameMaster surface's `<leader>` word is never
// typed here; `decisions` is the GameMaster's read path, and `system`, `lfg`, `for` and `reloadplans` are GameMaster only.
inline std::vector<std::string> const& PlayerRunVerbs()
{
    static std::vector<std::string> const kVerbs = { "start", "stop", "pause", "resume", "skip", "status", "events", "list", "mode", "here" };
    return kVerbs;
}

inline bool IsPlayerRunVerb(std::string const& verb)
{
    for (std::string const& known : PlayerRunVerbs())
        if (verb == known)
            return true;
    return false;
}

// A `.tb run` word that is not a player run word: it exists on the GameMaster surface, so the player surface refuses it
// `unsupported` rather than `unknown-verb`.
inline bool IsNonPlayerRunWord(std::string const& verb)
{
    static char const* const kWords[] = { "decisions", "system", "lfg", "for", "reloadplans" };
    for (char const* known : kWords)
        if (verb == known)
            return true;
    return false;
}

// Every `.bot run` verb, "start, stop, pause, resume, skip, status, events, list, mode, here", for one help line.
inline std::string PlayerRunVerbList()
{
    std::string list;
    for (std::string const& verb : PlayerRunVerbs())
    {
        if (!list.empty())
            list += ", ";
        list += verb;
    }
    return list;
}

enum class RunRefusal : uint8_t
{
    None,
    Disabled,
    NotBound,
};

struct RunFacts
{
    RC::FeatureGates gates;
    bool bound = false;
    RC::BindingKind kind = RC::BindingKind::Remote;
    std::string verb;
};

struct RunDecision
{
    RunRefusal refusal = RunRefusal::None;
    std::string code;
    std::string text;
};

inline std::string PlayerRunOffText(RC::BindingKind kind, RC::FeatureGates const& gates)
{
    if (!gates.dungeonSelfClear)
        return "The run leader is off (AiPlayerbot.DungeonSelfClear = 0).";
    switch (kind)
    {
        case RC::BindingKind::Remote:
            return "Your binding is the outside one: the remote commander is off (AiPlayerbot.RemoteCommander = 0).";
        case RC::BindingKind::InParty:
            return "With AiPlayerbot.RemoteCommander = 0 an in-party binding cannot run a bot-led plan.";
        case RC::BindingKind::PlayerLed:
            return "Player-led runs are off (AiPlayerbot.DungeonSelfClear = 0).";
        case RC::BindingKind::System:
            return "A server-owned party is run by the server, not by a player.";
    }
    return "Runs are off.";
}

// The run surface's decision: the one switch, the caller's binding, then the card's own shape. The verb allowlist and the
// run's own preflight answer before this, so a refused word or a bad plan is never reported as `not-bound`.
inline RunDecision JudgeRun(RunFacts const& facts)
{
    auto fixed = [](RunRefusal refusal, char const* code, std::string text)
    {
        RunDecision decision;
        decision.refusal = refusal;
        decision.code = code;
        decision.text = std::move(text);
        return decision;
    };

    if (!RC::RunSurfaceOn(facts.gates))
        return fixed(RunRefusal::Disabled, "disabled", "The run leader is off (AiPlayerbot.DungeonSelfClear = 0).");
    if (!facts.bound)
        return fixed(RunRefusal::NotBound, "not-bound",
            "You command no group: join a party with your bots (a start binds it), or use .bot commander bind <LeadBot> [<Bot> ...]");
    if (!RC::RunAllowed(facts.kind, facts.gates))
        return fixed(RunRefusal::Disabled, "disabled", PlayerRunOffText(facts.kind, facts.gates));
    return RunDecision{};
}

// ---- A start that binds the caller's own party (#866) ----

// A `.bot run start` with no binding binds the caller's party first, but only when that start could then run at all: the run surface
// is on and an in-party binding may start a run. With the run leader off, every start would bind, be refused and release again.
inline bool AutoBindsParty(std::string const& verb, bool bound, bool inGroup, RC::FeatureGates const& gates)
{
    return verb == "start" && !bound && inGroup && RC::RunSurfaceOn(gates) &&
        RC::BindingKindEnabled(RC::BindingKind::InParty, gates) && RC::RunAllowed(RC::BindingKind::InParty, gates);
}

enum class StartPath : std::uint8_t
{
    WordsRefused,    // the start's own words (a modifier, the named plan, `from`) are wrong: nothing was bound
    BindRefused,     // the party could not be bound: nothing changed
    BindUnread,      // the bind answered ok but its binding could not be read back: released again
    Refused,         // JudgeRun refused
    NotStarted,      // the run itself refused the start
    Started,
};

// The steps of a start, in order, over the caller's Ops (the host's, or a test's fake):
//   bool CheckWords()                 checks what the start's words alone can tell before a bind; on a refusal it has answered, and false
//   bool BindParty()                  binds the caller's party; on a refusal it has answered, and false
//   bool ReadBinding(RunFacts&)       reads the binding back into facts.bound and facts.kind
//   void Refuse(RunDecision const&)   answers JudgeRun's refusal
//   void RefuseUnread()               answers a bind whose binding could not be read back
//   bool Start(bool autoBound)        starts the run; on a refusal it has answered, and false
//   void Release()                    drops the binding this start made: no stay, no other order, the kits follow the release
// Every refusal after an automatic bind releases that bind once; a start on a binding the caller already had never releases it.
template <class Ops>
StartPath DriveStart(RunFacts facts, bool inGroup, Ops& ops)
{
    bool autoBound = false;
    if (AutoBindsParty(facts.verb, facts.bound, inGroup, facts.gates))
    {
        if (!ops.CheckWords())
            return StartPath::WordsRefused;
        if (!ops.BindParty())
            return StartPath::BindRefused;
        autoBound = true;
        if (!ops.ReadBinding(facts) || !facts.bound)
        {
            ops.RefuseUnread();
            ops.Release();
            return StartPath::BindUnread;
        }
    }
    RunDecision const decision = JudgeRun(facts);
    if (decision.refusal != RunRefusal::None)
    {
        ops.Refuse(decision);
        if (autoBound)
            ops.Release();
        return StartPath::Refused;
    }
    if (!ops.Start(autoBound))
    {
        if (autoBound)
            ops.Release();
        return StartPath::NotStarted;
    }
    return StartPath::Started;
}

// The line a refused start says when it releases the party it bound: the bots are as they were before the start, nobody is told to stay.
inline std::string AutoBindReleaseText(bool rowKept)
{
    return rowKept
        ? "TortoiseBots: commander unbind: the run did not start; your party was released, but its saved binding could not be removed (.bot commander unbind)"
        : "TortoiseBots: commander unbind: the run did not start, so your party is released again";
}

// ---- R2: reading the captured `.tb cmd` reply ----

// One `key=value` word of a grammar-v2 line. The value is still percent-encoded, as the record wrote it.
struct CmdReplyField
{
    std::string key;
    std::string value;
};

struct CmdReplyRecord
{
    std::string kind;
    std::vector<CmdReplyField> fields;
    bool continuation = false;   // a `<kind>+ ...` line: the tail of the record before it
};

// `cmd verb=place status=accepted bots=4 ... #p1`: the kind, then the `key=value` words; the caller's `#token` is the last word
// and is dropped here.
inline bool ParseCmdReplyLine(std::string_view line, CmdReplyRecord& out)
{
    out = CmdReplyRecord{};
    std::size_t i = 0;
    while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
        ++i;
    if (i >= line.size())
        return false;
    std::size_t const kindStart = i;
    while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i])))
        ++i;
    out.kind.assign(line.substr(kindStart, i - kindStart));
    if (out.kind.size() > 1 && out.kind.back() == '+')
    {
        out.continuation = true;
        out.kind.pop_back();
    }
    while (i < line.size())
    {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
            ++i;
        std::size_t const wordStart = i;
        while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i])))
            ++i;
        if (i == wordStart)
            break;
        std::string_view const word = line.substr(wordStart, i - wordStart);
        if (word[0] == '#')
            break;
        std::size_t const equals = word.find('=');
        if (equals == std::string_view::npos)
            continue;
        out.fields.push_back({ std::string(word.substr(0, equals)), std::string(word.substr(equals + 1)) });
    }
    return true;
}

// `<kind>-begin` and `<kind>-end`: the reply's markers, never a record.
inline bool IsReplyMarker(std::string_view kind)
{
    constexpr char const* kBegin = "-begin";
    constexpr char const* kEnd = "-end";
    return (kind.size() > 6 && kind.compare(kind.size() - 6, 6, kBegin) == 0) ||
        (kind.size() > 4 && kind.compare(kind.size() - 4, 4, kEnd) == 0);
}

inline CmdReplyField const* FindCmdField(CmdReplyRecord const& rec, std::string_view key)
{
    for (CmdReplyField const& field : rec.fields)
        if (field.key == key)
            return &field;
    return nullptr;
}

inline std::string CmdFieldValue(CmdReplyRecord const& rec, std::string_view key)
{
    CmdReplyField const* field = FindCmdField(rec, key);
    return field ? field->value : std::string();
}

inline bool HasCmdField(CmdReplyRecord const& rec, std::string_view key)
{
    return FindCmdField(rec, key) != nullptr;
}

inline std::uint32_t CmdCountValue(std::string_view value)
{
    return static_cast<std::uint32_t>(std::strtoul(std::string(value).c_str(), nullptr, 10));
}

// The end record's own count of what happened: `placed` for a placement, `released` for a released hold, `ok` for a tactical order
// or a task. The head's `bots=` is the number ADDRESSED, which counts a bot that refused too; the end record is the executor's
// answer to how many took the order. False when the end carries none (a read, a waiting placement): keep the head's number.
inline bool ConfirmedCmdCount(CmdReplyRecord const& end, std::uint32_t& out)
{
    for (std::string_view key : { std::string_view("placed"), std::string_view("released"), std::string_view("ok") })
        if (CmdReplyField const* field = FindCmdField(end, key))
        {
            out = CmdCountValue(field->value);
            return true;
        }
    return false;
}

// One record as a human line: its kind, then every key with its value decoded.
inline std::string CmdRecordText(CmdReplyRecord const& rec)
{
    std::string text = rec.kind;
    for (CmdReplyField const& field : rec.fields)
        text += " " + field.key + "=" + EncDecode(field.value);
    return text;
}

constexpr std::size_t kMaxCmdDetailLines = 12;

// What the captured `.tb cmd` reply means to a player. The accepted head (a `cmd` record with a status, or a task start naming
// its bot) is the ok, its count and its result the wire line; a read head (`status=read|shown|ok`) also prints its payload
// (`state=`, `set=`, `method=`); every other record (a per-bot refused row, a place slot, a `task` row) is one human line, at
// most twelve then a count. The one-line `error` is the refusal ONLY when the reply holds no record: `cmd::HandleCmd` answers a
// pending cursor placement's cancellation with one before the order's own records, and the order still runs. A reply with no
// record at all is `no-reply`, never a silent ok.
struct CmdOutcome
{
    bool ok = false;
    std::string code;                 // refusal code
    std::string message;              // refusal text, decoded
    std::string verb;
    std::string scope;                // `party` or `bot:<Name>`
    std::uint32_t count = 0;          // the bots that took the order (the end record's own count, else the head's)
    std::uint32_t refused = 0;        // the bots the end record says refused, 0 when it says none
    std::string result;               // the accepted record's decoded `result`, "" when it has none
    std::vector<std::string> lines;   // the human row lines
    std::vector<std::string> wire;    // TBM lines the handler emitted (ACTION_TARGET/PENDING), verbatim
};

inline CmdOutcome ReadCmdReply(std::vector<std::string> const& lines)
{
    CmdOutcome out;
    std::vector<std::string> rows;
    bool sawReply = false;
    bool sawError = false;
    bool head = false;
    bool confirmed = false;              // the end record carried the executor's own count
    std::uint32_t confirmedCount = 0;
    std::uint32_t records = 0;
    std::string firstRefusalCode;
    std::string firstRefusalMsg;
    for (std::string const& line : lines)
    {
        // The task handler's live lines (TBM:ACTION_TARGET/PENDING) are not
        // grammar records: keep them verbatim for the addon.
        if (line.rfind("TBM:", 0) == 0)
        {
            out.wire.push_back(line);
            continue;
        }
        CmdReplyRecord rec;
        if (!ParseCmdReplyLine(line, rec))
            continue;
        if (IsReplyMarker(rec.kind))
        {
            sawReply = true;
            if (out.verb.empty())
                out.verb = EncDecode(CmdFieldValue(rec, "verb"));
            // The end record is the executor's answer: the head's `bots=` counts a refused bot too, so the ack reads what happened.
            if (ConfirmedCmdCount(rec, confirmedCount))
                confirmed = true;
            if (CmdReplyField const* refused = FindCmdField(rec, "refused"))
                out.refused = CmdCountValue(refused->value);
            continue;
        }
        if (rec.continuation)
        {
            if (!rows.empty())
                rows.back() += " " + CmdRecordText(rec);
            else if (head)
                rows.push_back(CmdRecordText(rec));   // a head split past the line budget: keep the tail it carried
            continue;
        }
        if (rec.kind == "error")
        {
            sawReply = true;
            sawError = true;
            out.code = CmdFieldValue(rec, "code");
            out.message = EncDecode(CmdFieldValue(rec, "msg"));
            continue;
        }
        if (rec.kind != "cmd" && rec.kind != "task")
            continue;
        sawReply = true;
        ++records;
        std::string const status = CmdFieldValue(rec, "status");
        bool const botRow = HasCmdField(rec, "bot");
        // The head: `cmd verb=.. status=accepted|waiting ...`, or a task start (`cmd verb=loot bot=Name status=accepted`). A
        // refused row and a place slot row are extras.
        if (!head && rec.kind == "cmd" && !status.empty() && status != "refused" && status != "failed" &&
            (!botRow || status == "accepted"))
        {
            head = true;
            out.verb = EncDecode(CmdFieldValue(rec, "verb"));
            CmdReplyField const* bots = FindCmdField(rec, "bots");
            if (bots)
                out.count = static_cast<std::uint32_t>(std::strtoul(bots->value.c_str(), nullptr, 10));
            else if (botRow)
                out.count = 1;
            out.result = EncDecode(CmdFieldValue(rec, "result"));
            out.scope = botRow ? "bot:" + EncDecode(CmdFieldValue(rec, "bot")) : std::string("party");
            if (out.result.rfind("party ", 0) == 0)
                out.scope = "party";
            else if (out.result.rfind("bot:", 0) == 0)
            {
                // The first word is the scope: a result can add its own words after it (`bot:<Name> 1 family=<f>` from `cc`).
                std::size_t const space = out.result.find(' ');
                out.scope = space == std::string::npos ? out.result : out.result.substr(0, space);
            }
            // A read answers with its payload in the head (`state=`, `set=`, `method=`): the ok line alone would throw the answer away.
            if (status == "read" || status == "shown" || status == "ok")
                rows.push_back(CmdRecordText(rec));
            continue;
        }
        if ((status == "refused" || status == "failed") && firstRefusalCode.empty() && firstRefusalMsg.empty())
        {
            firstRefusalCode = CmdFieldValue(rec, "code");
            firstRefusalMsg = EncDecode(CmdFieldValue(rec, "msg"));
        }
        rows.push_back(CmdRecordText(rec));
    }
    if (sawError && !head && records == 0)
    {
        out.ok = false;
        return out;
    }
    if (!sawReply)
    {
        out.code = "no-reply";
        out.message = "the order answered nothing";
        out.ok = false;
        return out;
    }
    out.ok = true;
    if (!head)
    {
        out.count = records;
        out.scope = "party";
    }
    if (confirmed)
        out.count = confirmedCount;
    if (confirmed && confirmedCount == 0 && out.refused > 0)
    {
        out.ok = false;
        out.code = firstRefusalCode.empty() ? std::string("refused") : firstRefusalCode;
        out.message = firstRefusalMsg.empty() ? (std::to_string(out.refused) + " bot(s) refused") : firstRefusalMsg;
    }
    std::string const prefix = "TortoiseBots: " + (out.verb.empty() ? std::string("cmd") : "cmd " + out.verb) + ": ";
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        if (i == kMaxCmdDetailLines)
        {
            out.lines.push_back(prefix + "... " + std::to_string(rows.size() - kMaxCmdDetailLines) + " more");
            break;
        }
        out.lines.push_back(prefix + rows[i]);
    }
    return out;
}

// The one line a player reads first for an accepted order: the confirmed count, the refused count when some bots did not take it,
// then the executor's own result. Both transports say it: the human line and the wire ACK count the same number (`count`).
inline std::string CmdOkLine(std::string const& verb, CmdOutcome const& out)
{
    std::string line = "TortoiseBots: cmd " + verb + ": ok " + std::to_string(out.count) +
        (out.count == 1 ? " bot" : " bots");
    if (out.refused)
        line += " (" + std::to_string(out.refused) + " refused)";
    if (!out.result.empty())
        line += " - " + out.result;
    return line;
}

// What the unbind's hold order really did: queued for the lead, refused by its engine (`stayCode`/`stayDetail` are h3::QueueOrder's answer), no lead
// in the world to reach, or a lead that does not answer the caller's command any more (another commander holds it, or its binding entry had lapsed), so
// no stay may be queued under it. The binding is gone either way, so a second unbind answers not-bound and retries nothing: a hold that did not happen
// says so, and names the command that still does (`.bot stay <Lead>`, a player's own single-bot order).
enum class StayOutcome : uint8_t
{
    Queued,
    Refused,
    NoLead,
    Elsewhere,
};

struct UnbindFacts
{
    std::string leadName;
    std::size_t released = 0;   // every bot the release took: the saved record's and h3's, offline or gone from the party included
    StayOutcome stay = StayOutcome::Queued;
    std::string stayCode;
    std::string stayDetail;
    bool rowKept = false;       // the stored row's DELETE did not land: the binding may come back after a restart, so the answer is not a success
};

// The sentence an incomplete release answers with (the human line and the wire ERR read the same words). The delete either failed or could
// not be confirmed by the database: both mean the saved row may still be there, so the answer never claims the binding is gone for good.
inline std::string UnbindKeptText()
{
    return "the release ended the binding, but the saved row's delete is not confirmed (the delete failed or the database did not answer): it is retried, and a restart before it lands could restore the binding";
}

inline std::vector<std::string> UnbindLines(UnbindFacts const& facts)
{
    std::string const lead = facts.leadName.empty() ? std::string("the lead bot") : facts.leadName;
    std::string const release = "TortoiseBots: commander unbind: you no longer command " + lead + "'s group";
    std::vector<std::string> lines;
    switch (facts.stay)
    {
        case StayOutcome::Queued:
            // "ok" is only for a release nothing can undo: a kept row makes the answer incomplete, and its own line says why.
            lines.push_back("TortoiseBots: commander unbind: " + std::string(facts.rowKept ? "" : "ok ") + "you no longer command " + lead +
                "'s group; it holds where it stands");
            break;
        case StayOutcome::Refused:
        {
            std::string text = release + "; the stay order was refused (" +
                (facts.stayCode.empty() ? std::string("refused") : facts.stayCode) +
                (facts.stayDetail.empty() ? std::string() : ": " + facts.stayDetail) + "). Use .bot stay " + lead + " to hold it";
            lines.push_back(std::move(text));
            break;
        }
        case StayOutcome::NoLead:
            lines.push_back(release + "; " + lead + " is not in the world, so the hold order could not be given");
            break;
        case StayOutcome::Elsewhere:
            lines.push_back(release + "; no hold order was given: " + lead +
                " is not under your command any more (another commander holds it, or the engine had already let it go)");
            break;
    }
    if (facts.rowKept)
        lines.push_back("TortoiseBots: commander unbind: incomplete: " + UnbindKeptText());
    return lines;
}

// ---- R2 execution budget: per-player rate bucket and per-commander world-tick cap ----

class OrderRateBucket
{
public:
    static constexpr std::uint32_t kCapacity = 5;
    static constexpr std::uint32_t kRefillMs = 200;
    static constexpr std::uint64_t kIdleMs = 2000;

    bool Take(std::uint64_t nowMs)
    {
        if (!_started)
        {
            _started = true;
            _lastMs = nowMs;
            _tokens = kCapacity;
        }
        std::uint64_t const elapsed = nowMs > _lastMs ? nowMs - _lastMs : 0;
        std::uint64_t const slices = elapsed / kRefillMs;
        if (slices)
        {
            _lastMs += slices * kRefillMs;
            std::uint64_t const refilled = std::uint64_t(_tokens) + slices;
            _tokens = refilled > kCapacity ? kCapacity : static_cast<std::uint32_t>(refilled);
        }
        if (_tokens == 0)
            return false;
        --_tokens;
        return true;
    }

    bool Idle(std::uint64_t nowMs) const
    {
        if (!_started)
            return true;
        std::uint64_t const elapsed = nowMs > _lastMs ? nowMs - _lastMs : 0;
        std::uint64_t const refilled = std::uint64_t(_tokens) + elapsed / kRefillMs;
        return refilled >= kCapacity && elapsed >= kIdleMs;
    }

private:
    std::uint32_t _tokens = kCapacity;
    std::uint64_t _lastMs = 0;
    bool _started = false;
};

class OrderTickBudget
{
public:
    static constexpr std::uint32_t kMaxOrdersPerTick = 12;
    static constexpr std::uint64_t kMaxWorkUsPerTick = 4000;

    bool TryBegin()
    {
        if (_orders >= kMaxOrdersPerTick || _workUs >= kMaxWorkUsPerTick)
            return false;
        ++_orders;
        return true;
    }

    void RecordWork(std::uint64_t elapsedUs)
    {
        _workUs += elapsedUs;
    }

    void Reset()
    {
        _orders = 0;
        _workUs = 0;
    }

    std::uint32_t Orders() const { return _orders; }
    std::uint64_t WorkUs() const { return _workUs; }

private:
    std::uint32_t _orders = 0;
    std::uint64_t _workUs = 0;
};

// Per-commander execution budget for one world tick: one commander exhausting its cap never starves another, and an
// unbound or refused request never enters this table.
class CommanderTickBudgets
{
public:
    bool TryBegin(std::uint64_t commanderKey)
    {
        return _budgets[commanderKey].TryBegin();
    }

    void RecordWork(std::uint64_t commanderKey, std::uint64_t elapsedUs)
    {
        auto it = _budgets.find(commanderKey);
        if (it != _budgets.end())
            it->second.RecordWork(elapsedUs);
    }

    void Reset()
    {
        _budgets.clear();
    }

    void Forget(std::uint64_t commanderKey)
    {
        _budgets.erase(commanderKey);
    }

    OrderTickBudget const* Find(std::uint64_t commanderKey) const
    {
        auto it = _budgets.find(commanderKey);
        return it == _budgets.end() ? nullptr : &it->second;
    }

private:
    std::unordered_map<std::uint64_t, OrderTickBudget> _budgets;
};

struct OrderBudgetVerdict
{
    bool allowed = true;
    std::string code;
    std::string text;
};

inline OrderBudgetVerdict JudgeOrderBudget(bool playerRateOk, bool tickBudgetOk)
{
    if (!playerRateOk)
        return { false, "rate-limited", "too many commander orders at once; wait a moment and try again" };
    if (!tickBudgetOk)
        return { false, "busy", "the server's commander queue is busy this tick; try again in a moment" };
    return {};
}

// ---- R4: the perception feed (`.bot commander view on|off`) ----

enum class ViewRefusal : uint8_t
{
    None,
    Usage,
    NotBound,
    Disabled,
};

// `on` and `off` are the only modes; the word arrives lower case. The switch is read after the binding: the feed belongs to one
// binding, and a player with none is told that first.
inline bool ParseViewMode(std::string const& word, bool& on)
{
    if (word == "on")
    {
        on = true;
        return true;
    }
    if (word == "off")
    {
        on = false;
        return true;
    }
    return false;
}

inline ViewRefusal JudgeView(bool modeValid, bool bound, RC::FeatureGates const& gates)
{
    if (!modeValid)
        return ViewRefusal::Usage;
    if (!bound)
        return ViewRefusal::NotBound;
    if (!RC::ViewAllowed(gates))
        return ViewRefusal::Disabled;
    return ViewRefusal::None;
}

inline char const* ViewRefusalCode(ViewRefusal refusal)
{
    switch (refusal)
    {
        case ViewRefusal::Usage: return "usage";
        case ViewRefusal::NotBound: return "not-bound";
        case ViewRefusal::Disabled: return "disabled";
        default: return "";
    }
}

inline std::string ViewRefusalText(ViewRefusal refusal)
{
    switch (refusal)
    {
        case ViewRefusal::Usage: return ".bot commander view on|off";
        case ViewRefusal::NotBound: return "you command no group; use .bot commander bind party, or .bot commander bind <LeadBot> [<Bot> ...] [inparty]";
        case ViewRefusal::Disabled: return "the view is the remote commander's feed (AiPlayerbot.RemoteCommander = 1 turns it on)";
        default: return {};
    }
}
}
}
}
