// The player commander (TBF #300 round R1): `.bot commander bind|unbind|status`. The rule (who, which shape, which refusal
// first) is host/player/TbPlayerCommanderPure.h; this file reads the live objects, calls the same h3 body `.tb master` uses
// (h3::ApplyMaster) and answers over one builder, chat or the addon channel.
//
// No group surgery: the bind never invites, kicks, promotes or moves anyone; a player makes the Remote shape with the client
// (invite the bots, promote the lead, leave) and the InParty shape by staying. A bot of another Battle.net account is refused
// `not-yours`; a companion the caller HIRED passes that row, the hire ledger's recorded hirer being the caller, and only in
// the in-party shape (a Remote party is made by leaving the lead's party, which ends the hire).
#include "host/player/TbPlayerCommander.h"
#include "host/player/TbPlayerCommanderPure.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "CharacterCache.h"
#include "Group.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectGuid.h"
#include "Player.h"

#include "runtime/HireLifecycle.h"

#include "TbBotMgr.h"
#include "host/TbAddonPure.h"
#include "host/TbH3.h"
#include "host/TbHostLfgFill.h"
#include "host/TbOrdersApi.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/player/TbPlayerAuthPure.h"
#include "host/player/TbPlayerCmd.h"
#include "host/run/TbRunFacts.h"
#include "slice/SliceHybridPolicy.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace player
{
namespace cmdr
{
namespace RC = ::TortoiseBots::RemoteCommander;

namespace
{
std::string LowerWord(std::string_view word)
{
    std::string out;
    out.reserve(word.size());
    for (char c : word)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::vector<std::string> SplitWords(std::string_view text)
{
    std::vector<std::string> words;
    std::size_t i = 0;
    while (i < text.size())
    {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        std::size_t const begin = i;
        while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        if (i > begin)
            words.emplace_back(text.substr(begin, i - begin));
    }
    return words;
}

std::string_view AfterFirstWord(std::string_view text)
{
    std::size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    return text.substr(i);
}

} // namespace

bool InBattleground(Player const* player)
{
    if (!player || !player->GetMap())
        return false;
    return player->GetBattlegroundId() != 0 || player->GetMap()->IsBattlegroundOrArena();
}

namespace
{
bool Online(Player const* player)
{
    return player && player->IsInWorld();
}

std::string NameOf(ObjectGuid guid)
{
    if (Player* player = ObjectAccessor::FindPlayer(guid))
        if (!player->GetName().empty())
            return player->GetName();
    std::string name;
    if (sCharacterCache->GetCharacterNameByGuid(guid, name))
        return name;
    return "a bound bot";
}

} // namespace

// The hire ledger's recorded hirer, never the current master: a companion is created on a hire account, so the caller's
// Battle.net account owns nothing of it, and the ledger is what says whose hire it is.
bool HiredByCaller(Player const* hirer, Player const* bot)
{
    if (!hirer || !bot)
        return false;
    ObjectGuid const recorded = HireLifecycle::Instance().GetMaster(bot->GetGUID());
    return !recorded.IsEmpty() && recorded == hirer->GetGUID();
}

bool FilledByCaller(Player const* player, Player const* bot)
{
    if (!player || !bot)
        return false;
    return lfg::FillClaimsBotFor(player->GetGUID(), bot->GetGUID());
}

void Emit(Player* player, Outcome const& outcome)
{
    for (std::string const& line : outcome.lines)
        Say(player, line);
    Say(player, outcome.ok
        ? addon::pure::AckLine(outcome.intent, outcome.scope, outcome.count, outcome.detail)
        : addon::pure::ErrLine(outcome.intent, outcome.code, outcome.message));
}

Outcome Refused(std::string intent, std::string code, std::string text)
{
    Outcome outcome;
    outcome.intent = std::move(intent);
    outcome.ok = false;
    outcome.code = std::move(code);
    outcome.message = std::move(text);
    outcome.lines.push_back("TortoiseBots: " + outcome.intent + ": refused " + outcome.code + ": " + outcome.message);
    return outcome;
}

namespace
{
constexpr char const* kUsage =
    ".bot commander bind party [<LeadBot>] | .bot commander bind <LeadBot> [<Bot> ...] [inparty] | .bot commander unbind | .bot commander status | .bot commander view on|off";

bool HasToken(std::vector<std::string> const& words)
{
    for (std::string const& word : words)
        if (!word.empty() && word[0] == '#')
            return true;
    return false;
}

// The result of one bind: the decision, the bots it would take (lead first) and the facts it read.
struct BindAttempt
{
    BindFacts facts;
    std::vector<Player*> bots;   // lead first, host bots in the group's own order
};

BindAttempt ReadBindAttempt(Player* player, Caller const& caller, OwnerScope const& scope, std::vector<std::string> const& names,
    bool inPartyWord, bool raidWord, bool partyWord = false)
{
    BindAttempt attempt;
    BindFacts& facts = attempt.facts;
    facts.gates = Gates();
    facts.inPartyWord = inPartyWord;
    facts.partyWord = partyWord;
    facts.raidWord = raidWord;
    facts.nameCount = names.size();
    facts.callerInBg = InBattleground(player);
    // The authoritative answer, not the order view: a release a group hook recorded (the lead changed, the lead left) is still a binding until
    // the tick runs it, and a bind taken in that window would drop the pending cleanup and carry the old bots along.
    facts.callerAlreadyBound = cmd::BindingBusy(player->GetGUID());
    if (names.empty())
        return attempt;

    facts.leadName = names.front();
    Player* lead = nullptr;
    std::string code;
    ResolveBot(names.front(), lead, code);
    facts.leadFound = Online(lead);
    facts.leadIsBot = facts.leadFound && BotMgr::Instance().IsBot(lead->GetGUID());
    if (!facts.leadIsBot)
        return attempt;
    facts.leadInBg = InBattleground(lead);

    Group* group = lead->GetGroup();
    facts.leadGrouped = group != nullptr;
    if (!group)
        return attempt;
    facts.leadLeadsParty = group->GetLeaderGUID() == lead->GetGUID();
    facts.partyIsRaid = group->isRaidGroup();
    facts.partySize = group->GetMembersCount();
    facts.callerInLeadParty = group->IsMember(player->GetGUID());
    facts.callerLeadsParty = group->GetLeaderGUID() == player->GetGUID();

    std::vector<std::string> named;
    named.reserve(names.size() > 0 ? names.size() - 1 : 0);
    for (std::size_t i = 1; i < names.size(); ++i)
        named.push_back(LowerWord(names[i]));

    auto const readMember = [&](Player* member)
    {
        Member entry;
        entry.name = member->GetName();
        entry.verdict = Decide(caller, FactsOf(player, member, scope), Tier::Owner);
        entry.hireOfCaller = HiredByCaller(player, member);
        if (entry.hireOfCaller)
            entry.pendingDismissal = HireLifecycle::Instance().IsDismissalPending(member->GetGUID());
        entry.fillOfCaller = FilledByCaller(player, member);
        std::string guardCode, guardDetail;
        if (!h3::CheckBotAccess(player, member->GetGUID(), guardCode, guardDetail))
        {
            entry.foreign = true;
            entry.foreignCode = guardCode;
        }
        facts.members.push_back(std::move(entry));
        attempt.bots.push_back(member);
    };
    readMember(lead);
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        if (slot.guid == lead->GetGUID())
            continue;
        Player* member = ObjectAccessor::FindPlayer(slot.guid);
        if (!member || !BotMgr::Instance().IsBot(slot.guid))
        {
            if (slot.guid != player->GetGUID())
                facts.otherPlayerInRemoteParty = true;
            continue;
        }
        readMember(member);
    }

    // InParty: every host bot of the party other than the lead must be named (TB keptPartyHasUnnamedBot).
    for (std::size_t i = 1; i < facts.members.size(); ++i)
        if (std::find(named.begin(), named.end(), LowerWord(facts.members[i].name)) == named.end())
            facts.unnamedBotInParty = true;
    // Every named bot must stand in the lead's party.
    for (std::string const& name : named)
    {
        bool found = false;
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (LowerWord(slot.name) == name)
            {
                found = true;
                break;
            }
        if (!found)
        {
            facts.namedNotInParty = name;
            break;
        }
    }
    return attempt;
}

// Releases the binding only (h3's table, not the master): these are the caller's own characters, and a released bot
// keeps following the player (only `.tb master none` clears a master). Each kit follows the binding at the next engine tick.
void ReleaseBinding(std::vector<Player*> const& bots)
{
    std::vector<cmd::life::Kind> kinds;
    kinds.reserve(bots.size());
    for (Player* bot : bots)
    {
        h3::SetCommander(bot->GetGUID(), ObjectGuid::Empty);
        std::string code;
        h3::QueueRekit(bot, code);
        kinds.push_back(cmd::life::Kind::Normal);
    }
    cmd::NoteMaster(bots, kinds, nullptr, nullptr, 0);
}

// `bind party [<LeadBot>]`: the names are the caller's own party's bots, the lead picked by PickPartyLead; the rest is the
// in-party bind. Only the caller's group is read here; every refusal of the shape (gates, ownership, size, leader) is JudgeBind's.
bool PartyBindNames(Player* player, std::string const& named, std::vector<std::string>& names, Outcome& refusal)
{
    Group* group = player->GetGroup();
    if (!group)
    {
        refusal = Refused("commander bind", "not-grouped", "You are not in a party: group with your bots, or hire them, first.");
        return false;
    }
    std::vector<LeadCandidate> bots;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        if (slot.guid == player->GetGUID() || !BotMgr::Instance().IsBot(slot.guid))
            continue;
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        LeadCandidate candidate;
        candidate.online = Online(bot);
        candidate.name = candidate.online ? bot->GetName() : slot.name;
        candidate.canTank = candidate.online && slice::hybrid::CanLeadRun(unsigned(bot->GetClass())) && run::IsTankMember(bot);
        bots.push_back(std::move(candidate));
    }
    LeadPick const pick = PickPartyLead(bots, named);
    if (!pick.code.empty())
    {
        refusal = Refused("commander bind", pick.code, pick.text);
        return false;
    }
    names.push_back(bots[pick.index].name);
    for (std::size_t i = 0; i < bots.size(); ++i)
        if (i != pick.index && bots[i].online)     // a bot out of the world is left out, as a bind of named bots refuses it
            names.push_back(bots[i].name);
    return true;
}

Outcome Bind(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::vector<std::string> words = SplitWords(tail);
    bool inPartyWord = false;
    bool raidWord = false;
    while (!words.empty())
    {
        std::string const last = LowerWord(words.back());
        if (last == "inparty")
        {
            inPartyWord = true;
            words.pop_back();
            continue;
        }
        if (last == "raid")
        {
            raidWord = true;
            words.pop_back();
            continue;
        }
        break;
    }

    bool const partyWord = !words.empty() && LowerWord(words.front()) == "party";
    if (partyWord)
    {
        if (words.size() > 2 || inPartyWord)
            return Refused("commander bind", "usage", ".bot commander bind party [<LeadBot>]");
        std::vector<std::string> names;
        Outcome refusal;
        if (!PartyBindNames(player, words.size() == 2 ? words[1] : std::string(), names, refusal))
            return refusal;
        words = std::move(names);
        inPartyWord = true;
    }

    BindAttempt attempt = ReadBindAttempt(player, caller, scope, words, inPartyWord, raidWord, partyWord);
    BindDecision const decision = JudgeBind(attempt.facts);
    if (decision.refusal != BindRefusal::None)
        return Refused("commander bind", decision.code, decision.text);

    if (attempt.bots.empty())
        return Refused("commander bind", "bind-failed", "the party holds no bot to command.");

    Player* lead = attempt.bots.front();
    std::vector<h3::MasterRow> rows(attempt.bots.size());
    for (std::size_t i = 0; i < attempt.bots.size(); ++i)
        rows[i].bot = attempt.bots[i];
    h3::ApplyMaster(player, attempt.bots, lead, rows);

    std::vector<Player*> boundBots;
    h3::MasterRow const* failure = nullptr;
    for (h3::MasterRow const& row : rows)
    {
        if (row.refused)
        {
            if (!failure)
                failure = &row;
        }
        else if (row.bound)
            boundBots.push_back(row.bot);
    }
    if (failure)
    {
        // All or nothing: a row the host refused releases the rows that bound, so a half-bound party never stands. The
        // release keeps the caller's master (the bots are its own characters).
        if (!boundBots.empty())
            ReleaseBinding(boundBots);
        return Refused("commander bind", "bind-failed", failure->detail.empty() ? "the bots could not be bound right now." : failure->detail);
    }

    std::string names;
    for (Player* bot : boundBots)
    {
        if (!names.empty())
            names += ", ";
        names += bot->GetName();
    }
    Outcome outcome;
    outcome.intent = "commander bind";
    outcome.scope = "party";
    outcome.count = static_cast<std::uint32_t>(boundBots.size());
    outcome.detail = lead->GetName();
    outcome.lines.push_back("TortoiseBots: commander bind " + lead->GetName() + ": ok you command " +
        std::to_string(boundBots.size()) + " bots: " + names + "; orders: .bot cmd <order>" +
        (inPartyWord ? "; you stay in the party" : ""));
    return outcome;
}

Outcome Unbind(Player* player)
{
    cmd::ReleasedBinding binding;
    cmd::ReleaseResult const result = cmd::ReleasePlayerBinding(player->GetGUID(), binding);
    if (result == cmd::ReleaseResult::NotBound)
        return Refused("commander unbind", "not-bound",
            "you command no group; use .bot commander bind party, or .bot commander bind <LeadBot> [<Bot> ...] [inparty]");

    // Only a bot in the world has an engine to rebuild: its kit follows the binding, so it follows the release at the next tick.
    for (ObjectGuid guid : binding.bots)
        if (Player* bot = ObjectAccessor::FindPlayer(guid); Online(bot))
        {
            std::string code;
            h3::QueueRekit(bot, code);
        }

    // TB: the release hands the lead a stay order, and the answer says what really happened when it cannot be queued. Only the lead this release
    // really took is told to hold: one another commander holds now is theirs, and a stay queued for it would run under that commander.
    UnbindFacts facts;
    facts.leadName = NameOf(binding.lead);
    facts.released = binding.bots.size();
    facts.rowKept = result == cmd::ReleaseResult::RowKept;
    Player* lead = ObjectAccessor::FindPlayer(binding.lead);
    if (!binding.leadReleased)
        facts.stay = StayOutcome::Elsewhere;    // the saved lead answers another commander now: that bind is theirs
    else if (!Online(lead))
        facts.stay = StayOutcome::NoLead;
    else if (binding.hold.IsEmpty())
        facts.stay = StayOutcome::Elsewhere;    // its master moved under the entry: a stay would run under that master
    else
    {
        h3::OrderSpec stay;
        stay.verb = "stay";
        std::string code, detail;
        std::uint32_t seq = 0;
        if (h3::QueueOrder(lead, stay, code, detail, seq))
            facts.stay = StayOutcome::Queued;
        else
        {
            facts.stay = StayOutcome::Refused;
            facts.stayCode = code;
            facts.stayDetail = detail;
        }
    }

    Outcome outcome;
    outcome.intent = "commander unbind";
    outcome.scope = "party";
    outcome.count = static_cast<std::uint32_t>(facts.released);
    outcome.detail = facts.leadName;
    outcome.lines = UnbindLines(facts);
    if (facts.rowKept)
    {
        // The release happened, but its saved copy is still there: an ERR, so neither a player nor the addon reads the unbind as complete.
        outcome.ok = false;
        outcome.code = "release-incomplete";
        outcome.message = UnbindKeptText();
    }
    return outcome;
}

Outcome View(Player* player, std::string_view tail)
{
    std::vector<std::string> const words = SplitWords(tail);
    bool on = false;
    bool const modeValid = words.size() == 1 && ParseViewMode(LowerWord(words.front()), on);
    ObjectGuid lead;
    std::vector<ObjectGuid> members;
    bool const bound = cmd::ResolveBinding(player->GetGUID(), lead, members);
    ViewRefusal const refusal = JudgeView(modeValid, bound, Gates());
    if (refusal != ViewRefusal::None)
        return Refused("commander view", ViewRefusalCode(refusal), ViewRefusalText(refusal));
    if (!cmd::SetCommanderView(player->GetGUID(), on))
        return Refused("commander view", ViewRefusalCode(ViewRefusal::NotBound), ViewRefusalText(ViewRefusal::NotBound));

    Outcome outcome;
    outcome.intent = "commander view";
    outcome.scope = "party";
    outcome.count = static_cast<std::uint32_t>(members.size());
    outcome.detail = on ? "on" : "off";
    outcome.lines.push_back("TortoiseBots: commander view " + NameOf(lead) + ": " + outcome.detail);
    return outcome;
}

Outcome Status(Player* player)
{
    ObjectGuid leadGuid;
    std::vector<ObjectGuid> members;
    if (!cmd::ResolveBinding(player->GetGUID(), leadGuid, members))
        return Refused("commander status", "not-bound",
            "you command no group; use .bot commander bind party, or .bot commander bind <LeadBot> [<Bot> ...] [inparty]");

    std::vector<ObjectGuid> ordered;
    ordered.push_back(leadGuid);
    for (ObjectGuid guid : members)
        if (guid != leadGuid)
            ordered.push_back(guid);
    std::string list;
    for (ObjectGuid guid : ordered)
    {
        Player* bot = ObjectAccessor::FindPlayer(guid);
        if (!list.empty())
            list += ", ";
        list += (bot ? bot->GetName() : NameOf(guid));
        if (bot && !bot->IsAlive())
            list += " (dead)";
    }

    Outcome outcome;
    outcome.intent = "commander status";
    outcome.scope = "party";
    outcome.count = static_cast<std::uint32_t>(ordered.size());
    outcome.detail = NameOf(leadGuid);
    outcome.lines.push_back("TortoiseBots: commander status: you command " + outcome.detail + "'s group: " + list);
    return outcome;
}
} // namespace


Outcome BindParty(Player* player, Caller const& caller, OwnerScope const& scope, std::string const& lead)
{
    return Bind(player, caller, scope, lead.empty() ? std::string("party") : "party " + lead);
}

std::string ReleaseAutoBind(Player* player)
{
    // Not Unbind: that hands the lead a stay order, and a start that bound the party only to be refused must leave the bots as they were.
    // The binding is dropped and each kit follows the release at its next tick; no order is queued.
    cmd::ReleasedBinding binding;
    cmd::ReleaseResult const result = cmd::ReleasePlayerBinding(player->GetGUID(), binding);
    if (result == cmd::ReleaseResult::NotBound)
        return std::string();
    for (ObjectGuid guid : binding.bots)
        if (Player* bot = ObjectAccessor::FindPlayer(guid); Online(bot))
        {
            std::string code;
            h3::QueueRekit(bot, code);
        }
    return AutoBindReleaseText(result == cmd::ReleaseResult::RowKept);
}

bool SurfaceOn()
{
    return RC::CommanderSurfaceOn(Gates());
}

bool HandleCommander(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    if (!player)
        return false;

    std::vector<std::string> const words = SplitWords(tail);
    if (HasToken(words))
    {
        Emit(player, Refused("commander", "usage", "tokens are for .tb"));
        return true;
    }
    std::string const verb = words.empty() ? std::string() : LowerWord(words.front());
    std::string_view const args = AfterFirstWord(tail);
    if (verb == "bind")
    {
        Emit(player, Bind(player, caller, scope, args));
        return true;
    }
    if (verb == "unbind")
    {
        if (!SplitWords(args).empty())
        {
            Emit(player, Refused("commander unbind", "usage", ".bot commander unbind"));
            return true;
        }
        Emit(player, Unbind(player));
        return true;
    }
    if (verb == "status")
    {
        if (!SplitWords(args).empty())
        {
            Emit(player, Refused("commander status", "usage", ".bot commander status"));
            return true;
        }
        Emit(player, Status(player));
        return true;
    }
    if (verb == "view")
    {
        Emit(player, View(player, args));
        return true;
    }
    Emit(player, Refused("commander", "usage", kUsage));
    return true;
}
}
}
}

#else   // no engine: `.bot` stays the core's, and nothing of the commander surface exists

namespace TortoiseBots
{
namespace player
{
namespace cmdr
{
RemoteCommander::FeatureGates Gates() { return RemoteCommander::FeatureGates{}; }
bool SurfaceOn() { return false; }
bool HandleCommander(Player*, Caller const&, OwnerScope const&, std::string_view) { return false; }
}
}
}

#endif
