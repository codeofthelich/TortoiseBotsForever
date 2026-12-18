// Standalone test of the player commander rule (forever/src/host/player/TbPlayerCommanderPure.h, TBF #300 rounds R1 and R1b):
//   g++ -std=c++17 -O1 -Wall -Wextra -I forever/src -I . forever/tools/test_player_commander.cpp -o /tmp/test_player_commander
//
// The cases are the spec's R1 list: the refusal table in its order (one block each, plus the pairs where an earlier row must
// win), the two gates, the owner rule over every member, and the failing case the round exists for: a Remote party whose
// LEAD is owned but whose third member is a pool bot answers `not-yours` naming it. R1b adds the hire cases: a companion the
// caller hired passes the owner row (lead or member), but only in the `inparty` shape; the Remote shape refuses it
// `hire-in-party`, a hire whose end is already queued answers `hire-ending` in both shapes, and another player's hire and an
// in-run hire are still refused. #1270 adds the Group Finder fill bots: a fill bot in the caller's party passes the owner row
// (in-party bind and orders), the Remote shape refuses it `fill-in-party`, and another player's or an already released fill
// bot stays `not-yours`.
#include "host/player/TbPlayerCommanderPure.h"

#include <cstdio>
#include <utility>
#include <vector>
#include <string>

namespace c = TortoiseBots::player::cmdr;
namespace p = TortoiseBots::player;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

namespace
{
p::Verdict const Owned = p::Verdict::Allowed;
p::Verdict const Pool = p::Verdict::NotYours;

// A valid Remote bind: the tank leads a party of four, every member the caller's own character, the caller outside it.
c::BindFacts Remote()
{
    c::BindFacts f;
    f.gates.remoteCommander = true;
    f.leadName = "Mtank";
    f.nameCount = 1;
    f.leadFound = true;
    f.leadIsBot = true;
    f.leadGrouped = true;
    f.leadLeadsParty = true;
    f.partySize = 4;
    f.members = {
        { "Mtank", Owned, false, false, false, "" },
        { "Mheal", Owned, false, false, false, "" },
        { "Mdps1", Owned, false, false, false, "" },
        { "Mdps2", Owned, false, false, false, "" },
    };
    return f;
}

// A valid InParty bind: the caller leads a party of five with the tank bot and three named bots in it.
c::BindFacts InParty()
{
    c::BindFacts f = Remote();
    f.inPartyWord = true;
    f.gates.remoteCommander = false;
    f.gates.dungeonSelfClear = true;
    f.nameCount = 4;
    f.partySize = 5;
    f.callerInLeadParty = true;
    f.callerLeadsParty = true;
    return f;
}

// A valid `.bot cmd` order: a Remote card of four owned bots, the caller outside it, a peaceful battleground-free world.
c::OrderFacts Order()
{
    c::OrderFacts f;
    f.gates.remoteCommander = true;
    f.bound = true;
    f.kind = c::RC::BindingKind::Remote;
    f.verb = "stay";
    f.members = {
        { "Mtank", Owned, false, false, false, "" },
        { "Mheal", Owned, false, false, false, "" },
        { "Mdps1", Owned, false, false, false, "" },
        { "Mdps2", Owned, false, false, false, "" },
    };
    return f;
}

bool Refused(c::BindFacts const& f, c::BindRefusal expected, char const* code)
{
    c::BindDecision const decision = c::JudgeBind(f);
    if (decision.refusal != expected || decision.code != code)
    {
        std::printf("FAIL expected %d/%s, got %d/%s (%s)\n", int(expected), code, int(decision.refusal),
            decision.code.c_str(), decision.text.c_str());
        return false;
    }
    return true;
}
}

int main()
{
    // THE FAILING CASE (the round's mutation target): a Remote party where only a NON-LEAD member is another account's bot.
    // The owner rule must walk every member, not stop at the lead.
    // case: bind_refuses_foreign_member_not_lead
    {
        c::BindFacts f = Remote();
        f.members[2].verdict = Pool;                    // a pool bot in the lead's party
        CHECK(!c::OwnerOfAll(f));
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.refusal == c::BindRefusal::NotOwned);
        CHECK(decision.code == "not-yours");
        CHECK(decision.name == "Mdps1");
        CHECK(decision.text.find("Mdps1") != std::string::npos);
        CHECK(decision.text.find("not one of your characters") != std::string::npos);
    }

    // A valid bind in both shapes is accepted with no code and no text.
    // case: valid_remote_and_inparty_bind
    {
        c::BindDecision const remote = c::JudgeBind(Remote());
        CHECK(remote.refusal == c::BindRefusal::None);
        CHECK(remote.code.empty());
        c::BindDecision const inparty = c::JudgeBind(InParty());
        CHECK(inparty.refusal == c::BindRefusal::None);
    }

    // Row 1: no lead name, and more than five names.
    // case: no_lead_name_usage
    {
        c::BindFacts f = Remote();
        f.nameCount = 0;
        f.leadName.clear();
        CHECK(Refused(f, c::BindRefusal::Usage, "usage"));
    }

    // case: six_names_usage
    {
        c::BindFacts f = Remote();
        f.nameCount = 6;
        CHECK(Refused(f, c::BindRefusal::Usage, "usage"));
        f.nameCount = 5;                                // five is the ceiling
        CHECK(c::DecideBind(f) == c::BindRefusal::None);
    }

    // Row 2: the `raid` word, before any switch and any world fact.
    // case: raid_word_unsupported
    {
        c::BindFacts f = Remote();
        f.raidWord = true;
        f.gates.remoteCommander = false;                // still row 2, not row 3
        CHECK(Refused(f, c::BindRefusal::Unsupported, "unsupported"));
    }

    // Row 3: the shape's own switch.
    // case: remote_off_when_RemoteCommander_0
    {
        c::BindFacts f = Remote();
        f.gates.remoteCommander = false;
        f.gates.dungeonSelfClear = true;
        CHECK(Refused(f, c::BindRefusal::Disabled, "disabled"));
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.text.find("AiPlayerbot.RemoteCommander = 0") != std::string::npos);
    }

    // case: inparty_on_with_selfclear_only
    {
        c::BindFacts f = InParty();
        f.gates.dungeonSelfClear = true;
        CHECK(c::DecideBind(f) == c::BindRefusal::None);
        f.gates.dungeonSelfClear = false;               // neither key: the in-party shape is off too
        CHECK(Refused(f, c::BindRefusal::Disabled, "disabled"));
    }

    // Row 4: a battleground or arena.
    // case: battleground_refused_for_caller_or_lead
    {
        c::BindFacts f = Remote();
        f.callerInBg = true;
        CHECK(Refused(f, c::BindRefusal::Battleground, "battleground"));
        f = Remote();
        f.leadInBg = true;
        CHECK(Refused(f, c::BindRefusal::Battleground, "battleground"));
    }

    // Row 5: one binding per commander.
    // case: already_bound_refused
    {
        c::BindFacts f = Remote();
        f.callerAlreadyBound = true;
        CHECK(Refused(f, c::BindRefusal::AlreadyBound, "already-bound"));
    }

    // Row 6: the lead must be an online host bot.
    // case: lead_not_found_or_not_a_bot
    {
        c::BindFacts f = Remote();
        f.leadFound = false;
        CHECK(Refused(f, c::BindRefusal::NotFound, "not-found"));
        f = Remote();
        f.leadIsBot = false;
        CHECK(Refused(f, c::BindRefusal::NotABot, "not-a-bot"));
    }

    // Row 7: the lead is in no party (and a Remote party of one has nothing to command).
    // case: lead_not_grouped_refused
    {
        c::BindFacts f = Remote();
        f.leadGrouped = false;
        f.partySize = 0;
        CHECK(Refused(f, c::BindRefusal::NotGrouped, "not-grouped"));
        f = Remote();
        f.partySize = 1;
        CHECK(Refused(f, c::BindRefusal::NotGrouped, "not-grouped"));
    }

    // Row 8: a raid group, or more than five characters.
    // case: raid_group_refused
    {
        c::BindFacts f = Remote();
        f.partyIsRaid = true;
        CHECK(Refused(f, c::BindRefusal::Raid, "raid"));
        f = Remote();
        f.partySize = 6;
        CHECK(Refused(f, c::BindRefusal::Raid, "raid"));
    }

    // Row 9: Remote, but the caller stands in the lead's party.
    // case: caller_in_lead_party_needs_inparty
    {
        c::BindFacts f = Remote();
        f.callerInLeadParty = true;
        CHECK(Refused(f, c::BindRefusal::InParty, "in-party"));
        CHECK(c::JudgeBind(f).text.find("Add inparty") != std::string::npos);
    }

    // Row 10: the caller is not in the party (InParty shape), or a named bot is elsewhere.
    // case: inparty_shape_needs_caller_in_party
    {
        c::BindFacts f = InParty();
        f.callerInLeadParty = false;
        CHECK(Refused(f, c::BindRefusal::NotInParty, "not-in-party"));
    }

    // case: named_bot_not_in_party_refused
    {
        c::BindFacts f = InParty();
        f.namedNotInParty = "Mheal";
        CHECK(Refused(f, c::BindRefusal::NotInParty, "not-in-party"));
        CHECK(c::JudgeBind(f).text.find("Mheal") != std::string::npos);
    }

    // Row 11: the leader of the party is somebody else.
    // case: lead_does_not_lead_its_party
    {
        c::BindFacts f = Remote();
        f.leadLeadsParty = false;
        CHECK(Refused(f, c::BindRefusal::NotLeader, "not-leader"));
    }

    // case: inparty_caller_does_not_lead
    {
        c::BindFacts f = InParty();
        f.callerLeadsParty = false;
        CHECK(Refused(f, c::BindRefusal::NotLeader, "not-leader"));
    }

    // Row 12: a Remote party holding another real player.
    // case: remote_party_with_player_refused
    {
        c::BindFacts f = Remote();
        f.otherPlayerInRemoteParty = true;
        CHECK(Refused(f, c::BindRefusal::PlayerInParty, "player-in-party"));
        // InParty allows other real players: only their bots are refused (row 14).
        c::BindFacts inparty = InParty();
        inparty.otherPlayerInRemoteParty = false;
        CHECK(c::DecideBind(inparty) == c::BindRefusal::None);
    }

    // Row 13: InParty and a bot of the party was not named.
    // case: inparty_unnamed_bot_refused
    {
        c::BindFacts f = InParty();
        f.unnamedBotInParty = true;
        CHECK(Refused(f, c::BindRefusal::UnnamedBot, "unnamed-bot"));
    }

    // Row 14: the owner rule over the lead too; an in-run bot keeps Decide's own code.
    // case: owner_of_all_includes_lead
    {
        c::BindFacts f = Remote();
        f.members[0].verdict = Pool;
        CHECK(!c::OwnerOfAll(f));
        CHECK(Refused(f, c::BindRefusal::NotOwned, "not-yours"));
        CHECK(c::JudgeBind(f).name == "Mtank");
        f.members[0].verdict = p::Verdict::InRun;
        CHECK(Refused(f, c::BindRefusal::NotOwned, "in-run"));
    }

    // A companion the caller HIRED passes the owner rows exactly as an owned character does (owner decision 2026-11-26):
    // the hire ledger's recorded hirer is the caller, so Decide answers not-yours (the hire account is not the caller's
    // Battle.net account) and the hire fact is what the rule accepts. The in-party shape is the one that takes it: there
    // the caller stays in the party the companion lives in. It holds for the lead and for a member.
    // case: bind_accepts_the_callers_hire_inparty
    {
        c::BindFacts f = InParty();
        f.members[1].verdict = Pool;
        f.members[1].hireOfCaller = true;
        CHECK(c::MemberOwned(f.members[1]));
        CHECK(c::OwnerOfAll(f));
        CHECK(c::DecideBind(f) == c::BindRefusal::None);

        c::BindFacts hiredLead = InParty();
        hiredLead.members[0].verdict = Pool;               // the hired tank leads
        hiredLead.members[0].hireOfCaller = true;
        CHECK(c::OwnerOfAll(hiredLead));
        CHECK(c::DecideBind(hiredLead) == c::BindRefusal::None);
    }

    // The Remote shape never takes a hire, the lead included: a Remote party is made by leaving the lead's party, and the
    // hire lifecycle reads that departure as a dismissal (the companion is logged off and its character deleted).
    // case: remote_bind_refuses_the_callers_hire
    {
        c::BindFacts f = Remote();
        f.members[1].verdict = Pool;
        f.members[1].hireOfCaller = true;
        CHECK(c::OwnerOfAll(f));                            // the owner row itself has no objection...
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.refusal == c::BindRefusal::HireOutOfParty);
        CHECK(decision.code == "hire-in-party");
        CHECK(decision.name == "Mheal");
        CHECK(decision.text.find("Mheal") != std::string::npos);
        CHECK(decision.text.find("companion you hired") != std::string::npos);
        CHECK(decision.text.find("inparty") != std::string::npos);

        c::BindFacts hiredLead = Remote();
        hiredLead.members[0].verdict = Pool;
        hiredLead.members[0].hireOfCaller = true;
        CHECK(Refused(hiredLead, c::BindRefusal::HireOutOfParty, "hire-in-party"));
        CHECK(c::JudgeBind(hiredLead).name == "Mtank");
    }

    // A bind a hire has already left the ledger for is no hire any more: the owner row refuses the companion as another
    // account's character, so a Remote bind is answered not-yours rather than accepted.
    // case: remote_bind_refuses_a_delisted_hire
    {
        c::BindFacts f = Remote();
        f.members[1].verdict = Pool;                        // hireOfCaller false: the ledger no longer names the caller
        CHECK(Refused(f, c::BindRefusal::NotOwned, "not-yours"));
    }

    // The hire fact covers the not-yours row only: a hire inside a running run is refused with Decide's own code, and one
    // hire of another player stays not-yours. Neither reads as the caller's just because some member is a hire.
    // case: hire_does_not_cover_other_rows_or_other_hirers
    {
        c::BindFacts f = Remote();
        f.members[1].verdict = Pool;
        f.members[1].hireOfCaller = true;
        f.members[2].verdict = p::Verdict::InRun;          // a hire of the caller, in a run
        f.members[2].hireOfCaller = true;
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.refusal == c::BindRefusal::NotOwned);
        CHECK(decision.code == "in-run");
        CHECK(decision.name == "Mdps1");

        c::BindFacts other = Remote();
        other.members[2].verdict = Pool;                   // another player's hire: no hire fact for this caller
        CHECK(!c::OwnerOfAll(other));
        CHECK(Refused(other, c::BindRefusal::NotOwned, "not-yours"));
        CHECK(c::JudgeBind(other).name == "Mdps1");
    }

    // A Group Finder fill bot of the caller's party passes the owner row like a hire: Decide answers not-yours (a pool bot is
    // not on the caller's account), and the fill's claim on it for the caller's entry is what makes it the caller's. It holds
    // for the lead and for a member.
    // case: bind_accepts_the_callers_fill_inparty
    {
        c::BindFacts f = InParty();
        f.members[1].verdict = Pool;
        f.members[1].fillOfCaller = true;
        CHECK(c::MemberOwned(f.members[1]));
        CHECK(c::OwnerOfAll(f));
        CHECK(c::DecideBind(f) == c::BindRefusal::None);

        c::BindFacts filledLead = InParty();
        filledLead.members[0].verdict = Pool;
        filledLead.members[0].fillOfCaller = true;
        CHECK(c::OwnerOfAll(filledLead));
        CHECK(c::DecideBind(filledLead) == c::BindRefusal::None);
    }

    // The Remote shape never takes a fill bot, the lead included: leaving the party ends the fill and the fill lets its bots
    // go, so the answer names the bot and says to use inparty.
    // case: remote_bind_refuses_the_callers_fill
    {
        c::BindFacts f = Remote();
        f.members[1].verdict = Pool;
        f.members[1].fillOfCaller = true;
        CHECK(c::OwnerOfAll(f));
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.refusal == c::BindRefusal::FillOutOfParty);
        CHECK(decision.code == "fill-in-party");
        CHECK(decision.name == "Mheal");
        CHECK(decision.text.find("Mheal") != std::string::npos);
        CHECK(decision.text.find("Group Finder fill") != std::string::npos);
        CHECK(decision.text.find("inparty") != std::string::npos);

        c::BindFacts filledLead = Remote();
        filledLead.members[0].verdict = Pool;
        filledLead.members[0].fillOfCaller = true;
        CHECK(Refused(filledLead, c::BindRefusal::FillOutOfParty, "fill-in-party"));
        CHECK(c::JudgeBind(filledLead).name == "Mtank");
    }

    // Another player's fill bot and a fill bot the fill already released carry no fill claim for this caller, so the owner
    // row refuses them as not-yours in both shapes.
    // case: bind_refuses_anothers_or_released_fill
    {
        c::BindFacts other = InParty();
        other.members[1].verdict = Pool;                    // fillOfCaller false: another player's fill
        CHECK(!c::OwnerOfAll(other));
        CHECK(Refused(other, c::BindRefusal::NotOwned, "not-yours"));
        CHECK(c::JudgeBind(other).name == "Mheal");

        c::BindFacts released = Remote();
        released.members[1].verdict = Pool;                 // fillOfCaller false: the fill released it
        CHECK(Refused(released, c::BindRefusal::NotOwned, "not-yours"));

        c::BindFacts otherLead = InParty();
        otherLead.members[0].verdict = Pool;
        CHECK(Refused(otherLead, c::BindRefusal::NotOwned, "not-yours"));
    }

    // Orders follow the same owner rule: a fill bot of the caller's party is ordered, another player's or a released one is
    // refused not-yours.
    // case: cmd_accepts_the_callers_fill
    {
        c::OrderFacts f = Order();
        f.members[1].verdict = Pool;
        f.members[1].fillOfCaller = true;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::None);
        f.members[1].fillOfCaller = false;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::NotOwned);
        CHECK(c::JudgeOrder(f).code == "not-yours");
    }

    // A companion the caller hired whose end is already queued is refused in both shapes, the lead included: it was removed
    // from its group, and the dismissal drain deletes it on a later tick whatever party it stands in by then (the drain reads
    // the hire record, never the group). The bind would be followed by the deletion, so it must not be written.
    // case: bind_refuses_a_hire_that_is_already_ending
    {
        c::BindFacts f = InParty();
        f.members[1].verdict = Pool;
        f.members[1].hireOfCaller = true;
        f.members[1].pendingDismissal = true;
        CHECK(c::MemberOwned(f.members[1]));                // the owner row passes it: the ending hire is its own row
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.refusal == c::BindRefusal::HireEnding);
        CHECK(decision.code == "hire-ending");
        CHECK(decision.name == "Mheal");
        CHECK(decision.text.find("Mheal") != std::string::npos);
        CHECK(decision.text.find("already ending") != std::string::npos);

        c::BindFacts lead = InParty();
        lead.members[0].verdict = Pool;
        lead.members[0].hireOfCaller = true;
        lead.members[0].pendingDismissal = true;
        CHECK(Refused(lead, c::BindRefusal::HireEnding, "hire-ending"));

        c::BindFacts remote = Remote();
        remote.members[2].verdict = Pool;
        remote.members[2].hireOfCaller = true;
        remote.members[2].pendingDismissal = true;
        CHECK(Refused(remote, c::BindRefusal::HireEnding, "hire-ending"));   // before hire-in-party: it is ending at all

        // The hire fact alone is not the row: a hire queued for dismissal that is NOT the caller's is refused by the owner row,
        // and an ordinary hire of the caller with no queued end binds as before (the case above).
        c::BindFacts other = Remote();
        other.members[1].verdict = Pool;
        other.members[1].pendingDismissal = true;           // hireOfCaller false: another player's hire
        CHECK(Refused(other, c::BindRefusal::NotOwned, "not-yours"));
    }

    // case: gm_owner_rows_pass
    // A GameMaster's rows arrive as Allowed from Decide (its GM pass, test_player_auth.cpp), so the pure rule sees a plain
    // valid bind: no owner refusal of its own.
    {
        c::BindFacts f = Remote();
        CHECK(c::OwnerOfAll(f));
        CHECK(c::DecideBind(f) == c::BindRefusal::None);
    }

    // Row 15: the ownership guard, with its own two codes.
    // case: foreign_member_refused_after_owner_rows
    {
        c::BindFacts f = Remote();
        f.members[1].foreign = true;
        f.members[1].foreignCode = "foreign-bot";
        c::BindDecision const decision = c::JudgeBind(f);
        CHECK(decision.refusal == c::BindRefusal::Foreign);
        CHECK(decision.code == "foreign-bot");
        CHECK(decision.name == "Mheal");
        f.members[1].foreignCode = "foreign-lead";
        CHECK(c::JudgeBind(f).code == "foreign-lead");
        // An owned-but-elsewhere bot passes the owner rule, so the guard is what refuses it.
        CHECK(c::OwnerOfAll(f));
    }

    // ---- the pairs where an earlier row must win ----

    // Row 4 beats row 5: standing in a battleground is said before "you already command".
    // case: battleground_wins_over_already_bound
    {
        c::BindFacts f = Remote();
        f.callerInBg = true;
        f.callerAlreadyBound = true;
        CHECK(Refused(f, c::BindRefusal::Battleground, "battleground"));
    }

    // Row 9 beats row 11: "add inparty" is the useful answer even when the lead is not the leader.
    // case: caller_in_party_wins_over_not_leader
    {
        c::BindFacts f = Remote();
        f.callerInLeadParty = true;
        f.leadLeadsParty = false;
        CHECK(Refused(f, c::BindRefusal::InParty, "in-party"));
    }

    // Row 13 beats row 14: an unnamed party bot is the shape's fault, not the owner's.
    // case: unnamed_bot_wins_over_owner
    {
        c::BindFacts f = InParty();
        f.unnamedBotInParty = true;
        f.members[3].verdict = Pool;
        CHECK(Refused(f, c::BindRefusal::UnnamedBot, "unnamed-bot"));
    }

    // Every refusal answers a non-empty code and player text, and the code is a lower-case dashed word (the stable words
    // the docs and the addon read), never an account.
    // case: every_refusal_has_a_stable_code_and_text
    {
        std::vector<c::BindFacts> const fixtures = [&]
        {
            std::vector<c::BindFacts> out;
            c::BindFacts f = Remote(); f.nameCount = 0; out.push_back(f);
            f = Remote(); f.raidWord = true; out.push_back(f);
            f = Remote(); f.gates.remoteCommander = false; out.push_back(f);
            f = Remote(); f.callerInBg = true; out.push_back(f);
            f = Remote(); f.callerAlreadyBound = true; out.push_back(f);
            f = Remote(); f.leadFound = false; out.push_back(f);
            f = Remote(); f.leadIsBot = false; out.push_back(f);
            f = Remote(); f.leadGrouped = false; out.push_back(f);
            f = Remote(); f.partyIsRaid = true; out.push_back(f);
            f = Remote(); f.callerInLeadParty = true; out.push_back(f);
            f = InParty(); f.callerInLeadParty = false; out.push_back(f);
            f = Remote(); f.leadLeadsParty = false; out.push_back(f);
            f = Remote(); f.otherPlayerInRemoteParty = true; out.push_back(f);
            f = InParty(); f.unnamedBotInParty = true; out.push_back(f);
            f = Remote(); f.members[0].verdict = Pool; out.push_back(f);
            f = Remote(); f.members[0].verdict = Pool; f.members[0].hireOfCaller = true; out.push_back(f);
            f = Remote(); f.members[0].verdict = Pool; f.members[0].hireOfCaller = true; f.members[0].pendingDismissal = true; out.push_back(f);
            f = Remote(); f.members[0].foreign = true; f.members[0].foreignCode = "foreign-lead"; out.push_back(f);
            return out;
        }();
        for (c::BindFacts const& f : fixtures)
        {
            c::BindDecision const decision = c::JudgeBind(f);
            CHECK(decision.refusal != c::BindRefusal::None);
            CHECK(!decision.code.empty());
            CHECK(!decision.text.empty());
            for (char ch : decision.code)
                CHECK((ch >= 'a' && ch <= 'z') || ch == '-');
            CHECK(decision.text.find("account") == std::string::npos);
            CHECK(decision.text.find('@') == std::string::npos);
        }
    }

    // ---- R2: the order surface (`.bot cmd <order>`) ----

    // THE FAILING CASE (the round's mutation target): the card's second member is another account's bot. The order-time
    // check walks every member, the lead included, and the first refusal is the answer; no order runs.
    // case: cmd_refuses_unowned_bound_bot
    {
        c::OrderFacts f = Order();
        f.members[1].verdict = Pool;
        c::OrderDecision const decision = c::JudgeOrder(f);
        CHECK(decision.refusal == c::OrderRefusal::NotOwned);
        CHECK(decision.code == "not-yours");
        CHECK(decision.name == "Mheal");
        CHECK(decision.text.find("Mheal") != std::string::npos);
        CHECK(decision.text.find("not one of your characters") != std::string::npos);
        // The lead is members[0] and is checked too.
        f = Order();
        f.members[0].verdict = Pool;
        CHECK(c::JudgeOrder(f).name == "Mtank");
    }

    // An owned card of a switched-on shape accepts the order.
    // case: valid_order_accepted
    {
        CHECK(c::JudgeOrder(Order()).refusal == c::OrderRefusal::None);
        c::OrderFacts inparty = Order();
        inparty.kind = c::RC::BindingKind::InParty;
        CHECK(c::JudgeOrder(inparty).refusal == c::OrderRefusal::None);    // RemoteCommander on: the in-party card may order
    }

    // The allowlist is `.tb cmd`'s player-safe set (after the two-word folds) and nothing else: a future GameMaster-only verb
    // never leaks to players, and a `#` word is refused before anything runs. A word the GameMaster's or the run leader's
    // surface owns answers `unsupported`, a made-up word `unknown-verb` (issue #462: both answer, neither is silent).
    // case: cmd_allowlist_rejects_unknown_and_token
    {
        for (char const* verb : { "move", "walk", "attack", "pull", "pullback", "focus", "cc", "rest", "revive", "stay",
                                  "follow", "hold", "stop", "flee", "guard", "stance", "engage", "rebuff", "interrupt",
                                  "aoe", "autocc", "sap", "corpserun", "loot", "open", "use", "gossip", "lootmethod",
                                  "state", "place", "rally", "fallback", "back", "resume" })
            CHECK(c::IsPlayerCmdVerb(verb));
        for (char const* verb : { "", "tele", "summon", "ritual", "scout", "enter", "skip", "mode", "lfg", "system", "#p1" })
            CHECK(!c::IsPlayerCmdVerb(verb));
        for (char const* verb : { "tele", "summon", "enter", "ritual", "scout", "master", "layout", "plan", "run" })
        {
            CHECK(c::IsNonPlayerCmdWord(verb));
            CHECK(!c::IsPlayerCmdVerb(verb));
        }
        for (char const* verb : { "", "frob", "teleportt", "MOVES", "#p1", "raid" })
            CHECK(!c::IsNonPlayerCmdWord(verb));
        // The help line and the allowlist are one list: every printed word passes, and the count matches.
        CHECK(c::PlayerCmdVerbs().size() == 34);
        CHECK(c::PlayerCmdVerbList() ==
              "move, walk, attack, pull, pullback, focus, cc, rest, revive, stay, follow, hold, stop, flee, guard, stance, "
              "engage, rebuff, interrupt, aoe, autocc, sap, corpserun, loot, open, use, gossip, lootmethod, state, place, "
              "rally, fallback, back, resume");
        CHECK(c::CmdVerbOf({ "move", "1", "2", "3" }) == "move");
        CHECK(c::CmdVerbOf({ "MOVE" }) == "move");
        CHECK(c::CmdVerbOf({ "auto", "cc" }) == "autocc");
        CHECK(c::CmdVerbOf({ "corpse", "run" }) == "corpserun");
        CHECK(c::CmdVerbOf({ "fall", "back" }) == "fallback");
        CHECK(c::CmdVerbOf({}).empty());
        CHECK(c::OrderHasToken({ "move", "#p1" }));
        CHECK(c::OrderHasToken({ "#p1" }));
        CHECK(!c::OrderHasToken({ "move", "1" }));
    }

    // The cursor anchor is `.tb`'s own pending request (it needs the GM surface's minimap ping); a player places with
    // `here|target|tank|at:`. Only a `place` naming `cursor` is refused; another verb's `cursor` word is that verb's business.
    // case: cmd_place_cursor_refused
    {
        CHECK(c::CmdNamesCursor({ "place", "line", "cursor" }, "place"));
        CHECK(c::CmdNamesCursor({ "place", "circle", "cursor" }, "place"));
        CHECK(!c::CmdNamesCursor({ "place", "line", "here" }, "place"));
        CHECK(!c::CmdNamesCursor({ "rally", "cursor" }, "rally"));
    }

    // An InParty card with AiPlayerbot.RemoteCommander = 0 gets no orders: the run leader's own words would be needed.
    // case: order_off_inparty_when_remote_0
    {
        c::OrderFacts f = Order();
        f.gates.remoteCommander = false;
        f.gates.dungeonSelfClear = true;
        f.kind = c::RC::BindingKind::InParty;
        c::OrderDecision const decision = c::JudgeOrder(f);
        CHECK(decision.refusal == c::OrderRefusal::Disabled);
        CHECK(decision.code == "disabled");
        CHECK(decision.text.find("AiPlayerbot.RemoteCommander = 0") != std::string::npos);
        // The player's text never promises the run leader's in-game words (`enter`, `summon`): this surface refuses them as
        // unknown words, so the shared OrderOffText sentence would be a false instruction.
        CHECK(decision.text.find("enter") == std::string::npos);
        CHECK(decision.text.find("summon") == std::string::npos);
        // A player-led run's card is the same branch of the shared rule: without the remote commander only the run leader's
        // own in-game words would pass, and the player order set has neither.
        f.kind = c::RC::BindingKind::PlayerLed;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::Disabled);
        CHECK(c::JudgeOrder(f).text.find("AiPlayerbot.RemoteCommander = 0") != std::string::npos);
        CHECK(c::JudgeOrder(f).text.find("enter") == std::string::npos);
        // ...and its own switch is the self-clear key, named as such: with the remote commander on and the self-clear off,
        // saying "RemoteCommander = 0" would be false.
        f.gates.remoteCommander = true;
        f.gates.dungeonSelfClear = false;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::Disabled);
        CHECK(c::JudgeOrder(f).text.find("AiPlayerbot.DungeonSelfClear = 0") != std::string::npos);
        CHECK(c::JudgeOrder(f).text.find("RemoteCommander = 0") == std::string::npos);
        // A player-led card with both switches on is allowed its orders (and the shared rule's in-game word too).
        f.gates.dungeonSelfClear = true;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::None);
        f.verb = "enter";
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::None);
    }

    // The order is refused before the card is read when the whole surface is off, and a caller with no card is `not-bound`.
    // case: order_needs_the_surface_and_a_card
    {
        c::OrderFacts off = Order();
        off.gates.remoteCommander = false;
        off.gates.dungeonSelfClear = false;                // the surface is off with both keys
        off.bound = false;
        c::OrderDecision const decision = c::JudgeOrder(off);
        CHECK(decision.refusal == c::OrderRefusal::Disabled);
        CHECK(decision.text.find("AiPlayerbot.RemoteCommander = 0") != std::string::npos);
        CHECK(decision.text.find("AiPlayerbot.DungeonSelfClear = 0") != std::string::npos);

        c::OrderFacts unbound = Order();
        unbound.bound = false;
        CHECK(c::JudgeOrder(unbound).refusal == c::OrderRefusal::NotBound);
        CHECK(c::JudgeOrder(unbound).code == "not-bound");
    }

    // The card's switch is read before the world: an off shape answers `disabled` even in a battleground.
    // case: battleground_refused_after_the_switch
    {
        c::OrderFacts f = Order();
        f.callerInBg = true;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::Battleground);
        CHECK(c::JudgeOrder(f).code == "battleground");
        c::OrderFacts off = f;
        off.gates.remoteCommander = false;
        CHECK(c::JudgeOrder(off).refusal == c::OrderRefusal::Disabled);
    }

    // A bound bot inside a running run refuses the order with the player's own recovery word (`.bot run pause`), never the
    // GameMaster's `.tb run pause`.
    // case: cmd_refuses_in_run_member
    {
        c::OrderFacts f = Order();
        f.members[2].verdict = p::Verdict::InRun;
        c::OrderDecision const decision = c::JudgeOrder(f);
        CHECK(decision.refusal == c::OrderRefusal::NotOwned);
        CHECK(decision.code == "in-run");
        CHECK(decision.name == "Mdps1");
        CHECK(decision.text.find(".bot run pause") != std::string::npos);
    }

    // A hire the caller hired passes the order check as it passes the bind (R1b): only the not-yours row is covered.
    // case: cmd_accepts_the_callers_hire
    {
        c::OrderFacts f = Order();
        f.members[1].verdict = Pool;
        f.members[1].hireOfCaller = true;
        CHECK(c::JudgeOrder(f).refusal == c::OrderRefusal::None);
        f.members[1].verdict = p::Verdict::InRun;           // an in-run hire keeps Decide's code
        CHECK(c::JudgeOrder(f).code == "in-run");
    }

    // The accepted record of the real `.tb cmd` reply (`stance`, `engage`): the head names the scope and count, the decoded
    // result is the wire detail, and the markers and token never reach the player.
    // case: read_cmd_reply_stance_and_engage
    {
        c::CmdOutcome const stance = c::ReadCmdReply({
            "cmd-begin #c1",
            "cmd verb=stance status=accepted bots=5 result=party%205 stance=behind #c1",
            "cmd-end count=1 records=1 verb=stance lead=Mtank bots=5 ok=5 refused=0 #c1" });
        CHECK(stance.ok);
        CHECK(stance.verb == "stance");
        CHECK(stance.scope == "party");
        CHECK(stance.count == 5);
        CHECK(stance.result == "party 5");
        CHECK(stance.lines.empty());

        c::CmdOutcome const engage = c::ReadCmdReply({
            "cmd-begin #c2",
            "cmd verb=engage status=accepted bots=5 result=party%205 seconds=5 #c2",
            "cmd-end count=1 records=1 verb=engage lead=Mtank bots=5 ok=5 refused=0 #c2" });
        CHECK(engage.ok);
        CHECK(engage.verb == "engage");
        CHECK(engage.scope == "party");
        CHECK(engage.count == 5);
        CHECK(engage.result == "party 5");
    }

    // A bot-scoped answer carries its own scope: `result=bot:<Name> 1`.
    // case: read_cmd_reply_bot_scope
    {
        c::CmdOutcome const one = c::ReadCmdReply({
            "cmd-begin #c3",
            "cmd verb=stop status=accepted bots=1 result=bot%3AMtank%201 #c3",
            "cmd-end count=1 records=1 verb=stop lead=Mtank bots=1 ok=1 refused=0 #c3" });
        CHECK(one.ok);
        CHECK(one.scope == "bot:Mtank");
        CHECK(one.count == 1);
        CHECK(one.result == "bot:Mtank 1");
    }

    // The one-line `error` reply is a refusal with its decoded message; it is never read as an ok.
    // case: read_cmd_reply_error
    {
        c::CmdOutcome const refusal = c::ReadCmdReply({
            "error code=unreachable cmd=cmd msg=no%20walkable%20path%20to%20the%20point%3A%20nothing%20was%20moved #e1" });
        CHECK(!refusal.ok);
        CHECK(refusal.code == "unreachable");
        CHECK(refusal.message == "no walkable path to the point: nothing was moved");
        CHECK(refusal.lines.empty());
    }

    // Place rows: the accepted head is the answer, and each slot row (queued, nudged or refused) becomes one bounded human
    // line with its values decoded and the token dropped.
    // case: read_cmd_reply_place_rows
    {
        c::CmdOutcome const place = c::ReadCmdReply({
            "cmd-begin #p1",
            "cmd verb=place status=accepted bots=4 shape=circle gap=5.0 anchor=tank anchor_bot=Mtank radius=6.5 slots=4 #p1",
            "cmd bot=Mrogue verb=place role=melee slot=0 pos=-16.10,-45.02,-21.85 seq=42 #p1",
            "cmd bot=Mage verb=place role=ranged slot=1 pos=-14.50,-48.10,-21.85 seq=43 nudged=2.0 #p1",
            "cmd bot=Mhunter verb=place role=ranged slot=2 status=refused code=liquid msg=the%20slot%20is%20in%20water%20or%20lava #p1",
            "cmd-end count=5 records=5 verb=place lead=Mtank bots=4 placed=3 refused=1 #p1" });
        CHECK(place.ok);
        CHECK(place.verb == "place");
        CHECK(place.scope == "party");
        CHECK(place.count == 3);           // the end record's `placed=`: the head's `bots=4` counts the refused slot
        CHECK(place.refused == 1);
        CHECK(place.lines.size() == 3);
        CHECK(place.lines[0].find("TortoiseBots: cmd place:") == 0);
        CHECK(place.lines[0].find("bot=Mrogue") != std::string::npos);
        CHECK(place.lines[2].find("status=refused") != std::string::npos);
        CHECK(place.lines[2].find("msg=the slot is in water or lava") != std::string::npos);
        for (std::string const& line : place.lines)
            CHECK(line.find("#p1") == std::string::npos);
    }

    // A `place ... cursor` reply that is still waiting is the same head shape, read as an ok with no result.
    // case: read_cmd_reply_waiting_head
    {
        c::CmdOutcome const waiting = c::ReadCmdReply({
            "cmd-begin #p2",
            "cmd verb=place status=waiting anchor=cursor shape=circle gap=4.0 wait=30 #p2",
            "cmd-end count=1 records=1 verb=place pending=yes #p2" });
        CHECK(waiting.ok);
        CHECK(waiting.verb == "place");
        CHECK(waiting.count == 0);
        CHECK(waiting.lines.empty());
    }

    // Task verbs answer with a bot-scoped accepted record; `.tb cmd state` answers with `task` rows only, still an ok read.
    // case: read_cmd_reply_tasks
    {
        c::CmdOutcome const loot = c::ReadCmdReply({
            "TBM:ACTION_TARGET|cmd loot|bot:Mage|123456789|1592",
            "TBM:ACTION_PENDING|cmd loot|bot:Mage|60|123456789",
            "cmd-begin #l1",
            "cmd verb=loot bot=Mage status=accepted target=0000000000000000F130002C4A000001 #l1",
            "cmd-end count=1 records=1 verb=loot ok=1 refused=0 #l1" });
        CHECK(loot.ok);
        CHECK(loot.verb == "loot");
        CHECK(loot.scope == "bot:Mage");
        CHECK(loot.count == 1);
        CHECK(loot.wire.size() == 2);
        CHECK(loot.wire[0] == "TBM:ACTION_TARGET|cmd loot|bot:Mage|123456789|1592");
        CHECK(loot.wire[1] == "TBM:ACTION_PENDING|cmd loot|bot:Mage|60|123456789");

        c::CmdOutcome const state = c::ReadCmdReply({
            "cmd-begin #s1",
            "task bot=Mtank busy=no status=none #s1",
            "task bot=Mage busy=yes status=running verb=loot entry=1234 #s1",
            "cmd-end count=2 records=2 verb=state #s1" });
        CHECK(state.ok);
        CHECK(state.count == 2);
        CHECK(state.lines.size() == 2);
        CHECK(state.lines[1].find("bot=Mage") != std::string::npos);
        CHECK(state.lines[1].find("status=running") != std::string::npos);
    }

    // At most 12 record lines reach the player, then one count: a party order can answer one row per bot.
    // case: read_cmd_reply_is_bounded
    {
        std::vector<std::string> lines = {
            "cmd-begin #b1",
            "cmd verb=rebuff status=accepted bots=15 result=party%2015 #b1" };
        for (int i = 0; i < 15; ++i)
            lines.push_back("cmd bot=M" + std::to_string(i) + " verb=rebuff status=refused code=in-combat msg=a%20bot%20in%20a%20fight #b1");
        lines.push_back("cmd-end count=16 records=16 verb=rebuff lead=Mtank bots=15 ok=0 refused=15 #b1");
        c::CmdOutcome const bounded = c::ReadCmdReply(lines);
        CHECK(!bounded.ok);
        CHECK(bounded.code == "in-combat");
        CHECK(bounded.message == "a bot in a fight");
        CHECK(bounded.count == 0);         // the end record's `ok=0`: not one bot took the order
        CHECK(bounded.refused == 15);
        CHECK(bounded.lines.size() == 13);
        CHECK(bounded.lines.back().find("3 more") != std::string::npos);
    }

    // The ack counts what the executor confirmed, not what the head addressed: a tactical order that one bot took and two
    // refused answers `ok 1 bot (2 refused)`, and the wire ACK carries that same 1. The head alone (`bots=3`) said 3.
    // case: read_cmd_reply_confirmed_count_is_what_took_the_order
    {
        c::CmdOutcome const aoe = c::ReadCmdReply({
            "cmd-begin #a1",
            "cmd verb=aoe status=accepted bots=3 result=party%203 state=on #a1",
            "cmd bot=Mdps1 verb=aoe status=refused code=no-target msg=nothing%20to%20hit #a1",
            "cmd bot=Mdps2 verb=aoe status=refused code=no-target msg=nothing%20to%20hit #a1",
            "cmd-end count=3 records=3 verb=aoe lead=Mtank bots=3 ok=1 refused=2 #a1" });
        CHECK(aoe.ok);
        CHECK(aoe.count == 1);
        CHECK(aoe.refused == 2);
        CHECK(c::CmdOkLine("aoe", aoe) == "TortoiseBots: cmd aoe: ok 1 bot (2 refused) - party 3");
    }

    // A placement (or fallback) that put nobody in its slot with refusals is an error, never an ACK: the refusal rows
    // stay preserved, and the error carries the first refusal's code and message.
    // case: read_cmd_reply_place_with_nothing_placed
    {
        c::CmdOutcome const place = c::ReadCmdReply({
            "cmd-begin #p3",
            "cmd verb=place status=accepted bots=4 shape=line gap=2.0 anchor=here slots=4 #p3",
            "cmd bot=Mrogue verb=place role=melee slot=0 status=refused code=no-room msg=no%20free%20slot #p3",
            "cmd bot=Mheal verb=place role=healer slot=1 status=refused code=no-room msg=no%20free%20slot #p3",
            "cmd bot=Mdps1 verb=place role=melee slot=2 status=refused code=no-room msg=no%20free%20slot #p3",
            "cmd bot=Mdps2 verb=place role=ranged slot=3 status=refused code=no-room msg=no%20free%20slot #p3",
            "cmd-end count=5 records=5 verb=place lead=Mtank bots=4 placed=0 refused=4 #p3" });
        CHECK(!place.ok);
        CHECK(place.code == "no-room");
        CHECK(place.message == "no free slot");
        CHECK(place.count == 0);
        CHECK(place.refused == 4);
        CHECK(place.lines.size() == 4);
        CHECK(place.lines[0].find("bot=Mrogue") != std::string::npos);

        c::CmdOutcome const fb = c::ReadCmdReply({
            "cmd-begin #f1",
            "cmd verb=fallback status=accepted bots=2 gap=normal from=here rally=1.0,2.0,3.0 slots=2 #f1",
            "cmd bot=Mtank verb=fallback role=tank slot=0 status=refused code=queue-full msg=the%20bot%27s%20engine%20is%20not%20ticking%3A%2016%20orders%20wait #f1",
            "cmd bot=Mheal verb=fallback role=healer slot=1 status=refused code=queue-full msg=the%20bot%27s%20engine%20is%20not%20ticking%3A%2016%20orders%20wait #f1",
            "cmd-end count=3 records=3 verb=fallback lead=Mtank bots=2 placed=0 refused=2 #f1" });
        CHECK(!fb.ok);
        CHECK(fb.code == "queue-full");
        CHECK(fb.count == 0);
        CHECK(fb.refused == 2);
        CHECK(fb.lines.size() == 2);
    }

    // An end record that carries no count of its own (a read, a waiting placement) leaves the head's number alone.
    // case: read_cmd_reply_end_without_a_count_keeps_the_head
    {
        c::CmdOutcome const status = c::ReadCmdReply({
            "cmd-begin #t2",
            "cmd verb=aoe status=read bots=4 state=off #t2",
            "cmd-end count=1 records=1 verb=aoe #t2" });
        CHECK(status.count == 4);
        CHECK(status.refused == 0);
        CHECK(c::CmdOkLine("aoe", status) == "TortoiseBots: cmd aoe: ok 4 bots");
    }

    // Nothing at all is no answer, never a silent ok.
    // case: read_cmd_reply_no_reply
    {
        c::CmdOutcome const none = c::ReadCmdReply({});
        CHECK(!none.ok);
        CHECK(none.code == "no-reply");
    }

    // `cmd::HandleCmd` first answers a pending cursor placement's cancellation with one `error` line, then runs the order.
    // The order's own head is the answer: a stray error before it never turns an executed order into a refusal.
    // case: read_cmd_reply_error_before_a_head_is_not_the_answer
    {
        c::CmdOutcome const cancelled = c::ReadCmdReply({
            "error code=cancelled cmd=cmd msg=a%20later%20command%20from%20the%20commander%20replaced%20this%20cursor%20request #c1",
            "cmd-begin #c1",
            "cmd verb=stay status=accepted bots=4 result=party%204 #c1",
            "cmd-end count=1 records=1 verb=stay lead=Mtank bots=4 ok=4 refused=0 #c1" });
        CHECK(cancelled.ok);
        CHECK(cancelled.verb == "stay");
        CHECK(cancelled.count == 4);
        CHECK(cancelled.scope == "party");
    }

    // A result may carry words after its scope (`cc` answers `bot:<Name> 1 family=<f>`): the scope is its first word.
    // case: read_cmd_reply_result_words_after_the_scope
    {
        c::CmdOutcome const cc = c::ReadCmdReply({
            "cmd-begin #c4",
            "cmd verb=cc status=accepted bots=1 result=bot%3AMage%201%20family%3Dwolf #c4",
            "cmd-end count=1 records=1 verb=cc lead=Mtank bots=1 ok=1 refused=0 #c4" });
        CHECK(cc.ok);
        CHECK(cc.scope == "bot:Mage");
        CHECK(cc.count == 1);
        CHECK(cc.result == "bot:Mage 1 family=wolf");
    }

    // A read answers in its head: `aoe status` (`state=`), a bare `rally` (`set=`/`pos=`/`map=`) and `lootmethod`
    // (`method=`/`threshold=`) must print that payload, not only the ok line.
    // case: read_cmd_reply_read_head_keeps_its_payload
    {
        c::CmdOutcome const status = c::ReadCmdReply({
            "cmd-begin #t1",
            "cmd verb=aoe status=read bots=4 state=on #t1",
            "cmd-end count=1 records=1 verb=aoe #t1" });
        CHECK(status.ok);
        CHECK(status.lines.size() == 1);
        CHECK(status.lines[0].find("state=on") != std::string::npos);

        c::CmdOutcome const rally = c::ReadCmdReply({
            "cmd-begin #r1",
            "cmd verb=rally status=shown set=yes pos=-9100.80,-2005.30,132.90 map=1 inst=0 #r1",
            "cmd-end count=1 records=1 verb=rally set=1 #r1" });
        CHECK(rally.ok);
        CHECK(rally.lines.size() == 1);
        CHECK(rally.lines[0].find("set=yes") != std::string::npos);
        CHECK(rally.lines[0].find("pos=-9100.80,-2005.30,132.90") != std::string::npos);

        c::CmdOutcome const method = c::ReadCmdReply({
            "cmd-begin #m1",
            "cmd verb=lootmethod status=ok method=ffa threshold=2 #m1",
            "cmd-end count=1 records=1 verb=lootmethod #m1" });
        CHECK(method.ok);
        CHECK(method.lines.size() == 1);
        CHECK(method.lines[0].find("method=ffa") != std::string::npos);
        CHECK(method.lines[0].find("threshold=2") != std::string::npos);
    }

    // The unbind's answer says what really happened: a hold that was refused is not reported as a group that holds, and the
    // player is given the command that still works (the binding is gone, so a second unbind retries nothing).
    // case: unbind_reports_the_hold_that_really_happened
    {
        c::UnbindFacts f;
        f.leadName = "Mtank";
        f.released = 4;
        std::vector<std::string> const held = c::UnbindLines(f);
        CHECK(held.size() == 1);
        CHECK(held[0].find("ok you no longer command Mtank's group") != std::string::npos);
        CHECK(held[0].find("holds where it stands") != std::string::npos);
        // The lead's engine refused the stay order: the release stands, the hold does not.
        f.stay = c::StayOutcome::Refused;
        f.stayCode = "no-engine";
        f.stayDetail = "the bot has no running engine (`.tb engine <bot> on`)";
        std::vector<std::string> const refused = c::UnbindLines(f);
        CHECK(refused.size() == 1);
        CHECK(refused[0].find("you no longer command Mtank's group") != std::string::npos);
        CHECK(refused[0].find("holds where it stands") == std::string::npos);
        CHECK(refused[0].find("no-engine") != std::string::npos);
        CHECK(refused[0].find("no running engine") != std::string::npos);
        CHECK(refused[0].find(".bot stay Mtank") != std::string::npos);
        // No lead in the world: nothing could be told to hold.
        f.stay = c::StayOutcome::NoLead;
        f.stayCode.clear();
        f.stayDetail.clear();
        std::vector<std::string> const gone = c::UnbindLines(f);
        CHECK(gone.size() == 1);
        CHECK(gone[0].find("not in the world") != std::string::npos);
        CHECK(gone[0].find("holds where it stands") == std::string::npos);
    }

    // A release whose stored row's DELETE is not confirmed (it failed, or the database never answered) is not answered as a success: the
    // human text drops the "ok" and says the release is incomplete, and the caller has the wire text for its ERR. A complete release says neither.
    // case: unbind_says_an_incomplete_release
    {
        c::UnbindFacts f;
        f.leadName = "Mtank";
        f.released = 3;
        f.rowKept = true;
        std::vector<std::string> const lines = c::UnbindLines(f);
        CHECK(lines.size() == 2);
        CHECK(lines[0].find("ok ") == std::string::npos);
        CHECK(lines[0].find("you no longer command Mtank's group") != std::string::npos);
        CHECK(lines[1].find("incomplete") != std::string::npos);
        CHECK(lines[1].find("not confirmed") != std::string::npos);
        CHECK(lines[1].find("restart") != std::string::npos);
        CHECK(c::UnbindKeptText().find("not confirmed") != std::string::npos);
        f.rowKept = false;
        std::vector<std::string> const done = c::UnbindLines(f);
        CHECK(done.size() == 1);
        CHECK(done[0].find("ok you no longer command Mtank's group") != std::string::npos);
        CHECK(done[0].find("incomplete") == std::string::npos);
    }

    // The hold order goes only to a lead the release really took: one another commander holds now is reported as theirs, and no
    // stay is claimed for it. (The host reads the two facts with cmd::life::MayHoldAfterRelease.)
    // case: unbind_holds_only_a_lead_it_released
    {
        c::UnbindFacts f;
        f.leadName = "Mtank";
        f.released = 2;
        f.stay = c::StayOutcome::Elsewhere;
        std::vector<std::string> const lines = c::UnbindLines(f);
        CHECK(lines.size() == 1);
        CHECK(lines[0].find("you no longer command Mtank's group") != std::string::npos);
        CHECK(lines[0].find("not under your command") != std::string::npos);
        CHECK(lines[0].find("no hold order") != std::string::npos);
        CHECK(lines[0].find("holds where it stands") == std::string::npos);
        CHECK(lines[0].find(".bot stay") == std::string::npos);
    }

    // R3: `.bot run` takes the player run verbs (skip, list, mode and here since #729) and refuses the GameMaster's own run words as `unsupported`.
    // case: run_verb_list_and_non_player_words
    {
        for (char const* verb : { "start", "stop", "pause", "resume", "status", "events" })
            CHECK(c::IsPlayerRunVerb(verb));
        CHECK(c::IsPlayerRunVerb("skip"));
        CHECK(!c::IsPlayerRunVerb("decisions"));
        for (char const* word : { "decisions", "system", "lfg", "for", "reloadplans" })
            CHECK(c::IsNonPlayerRunWord(word));
        for (char const* word : { "list", "mode", "here", "skip" })
            CHECK(!c::IsNonPlayerRunWord(word));
        CHECK(!c::IsNonPlayerRunWord("start"));
        CHECK(c::PlayerRunVerbList() == "start, stop, pause, resume, skip, status, events, list, mode, here");
    }

    // The run surface's own gates: the one switch first, then the caller's card, then the card's shape.
    // case: run_needs_the_switch_and_a_card
    {
        c::RunFacts f;
        f.verb = "start";
        c::RunDecision decision = c::JudgeRun(f);
        CHECK(decision.refusal == c::RunRefusal::Disabled);
        CHECK(decision.code == "disabled");
        CHECK(decision.text.find("AiPlayerbot.DungeonSelfClear = 0") != std::string::npos);

        f.gates.dungeonSelfClear = true;
        f.bound = false;
        decision = c::JudgeRun(f);
        CHECK(decision.refusal == c::RunRefusal::NotBound);
        CHECK(decision.code == "not-bound");
        CHECK(decision.text.find(".bot commander bind") != std::string::npos);

        f.bound = true;
        f.kind = c::RC::BindingKind::InParty;
        CHECK(c::JudgeRun(f).refusal == c::RunRefusal::None);

        f.kind = c::RC::BindingKind::PlayerLed;
        CHECK(c::JudgeRun(f).refusal == c::RunRefusal::None);

        // A Remote card needs the remote commander: its bind itself is refused without it.
        f.kind = c::RC::BindingKind::Remote;
        decision = c::JudgeRun(f);
        CHECK(decision.refusal == c::RunRefusal::Disabled);
        CHECK(decision.code == "disabled");
        CHECK(decision.text.find("AiPlayerbot.RemoteCommander = 0") != std::string::npos);

        f.gates.remoteCommander = true;
        CHECK(c::JudgeRun(f).refusal == c::RunRefusal::None);
    }

    // Per-player rate bucket and per-world-tick execution budget for `.bot cmd` (shared by chat and addon).
    // case: cmd_rate_limit_and_tick_budget
    {
        c::OrderRateBucket bucket;
        std::uint64_t t = 1000;
        for (std::uint32_t i = 0; i < c::OrderRateBucket::kCapacity; ++i)
            CHECK(bucket.Take(t));
        CHECK(!bucket.Take(t));
        CHECK(!bucket.Take(t - 50));      // clock moving backwards refills nothing
        CHECK(!bucket.Take(t + c::OrderRateBucket::kRefillMs - 1));
        CHECK(bucket.Take(t + c::OrderRateBucket::kRefillMs));
        CHECK(!bucket.Take(t + c::OrderRateBucket::kRefillMs));
        CHECK(!bucket.Idle(t + c::OrderRateBucket::kRefillMs));
        CHECK(bucket.Idle(t + c::OrderRateBucket::kRefillMs +
            std::uint64_t(c::OrderRateBucket::kCapacity) * c::OrderRateBucket::kRefillMs + c::OrderRateBucket::kIdleMs));

        c::OrderTickBudget tick;
        for (std::uint32_t i = 0; i < c::OrderTickBudget::kMaxOrdersPerTick; ++i)
            CHECK(tick.TryBegin());
        CHECK(!tick.TryBegin());
        tick.Reset();
        CHECK(tick.TryBegin());
        tick.RecordWork(c::OrderTickBudget::kMaxWorkUsPerTick);
        CHECK(!tick.TryBegin());

        c::OrderBudgetVerdict const rateRefusal = c::JudgeOrderBudget(false, true);
        CHECK(!rateRefusal.allowed && rateRefusal.code == "rate-limited");
        c::OrderBudgetVerdict const busyRefusal = c::JudgeOrderBudget(true, false);
        CHECK(!busyRefusal.allowed && busyRefusal.code == "busy");
        CHECK(c::JudgeOrderBudget(true, true).allowed);
    }

    // Per-commander tick budget: exhausting one commander's tick quota never starves another, and unbound or refused requests
    // never enter or consume the tick quota.
    // case: cmd_per_commander_tick_budget_isolates_commanders_and_ignores_refused
    {
        c::CommanderTickBudgets budgets;
        std::uint64_t const cmdA = 101;
        std::uint64_t const cmdB = 202;
        std::uint64_t const cmdC = 303;
        std::uint64_t const unbound = 404;

        // Unbound or refused orders fail JudgeOrder before touching the tick quota.
        c::OrderFacts unboundFacts = Order();
        unboundFacts.bound = false;
        CHECK(c::JudgeOrder(unboundFacts).refusal == c::OrderRefusal::NotBound);
        CHECK(budgets.Find(unbound) == nullptr);

        // Commander A fills its per-tick order count; A becomes busy while B and C remain completely unaffected.
        for (std::uint32_t i = 0; i < c::OrderTickBudget::kMaxOrdersPerTick; ++i)
            CHECK(budgets.TryBegin(cmdA));
        CHECK(!budgets.TryBegin(cmdA));
        CHECK(budgets.TryBegin(cmdB));
        budgets.RecordWork(cmdB, c::OrderTickBudget::kMaxWorkUsPerTick);
        CHECK(!budgets.TryBegin(cmdB));
        CHECK(budgets.TryBegin(cmdC));

        budgets.Forget(cmdB);
        CHECK(budgets.Find(cmdB) == nullptr);
        CHECK(budgets.Find(cmdC) != nullptr);

        budgets.Reset();
        CHECK(budgets.Find(cmdA) == nullptr);
        CHECK(budgets.TryBegin(cmdA));
    }

    // R4: `.bot commander view on|off`. Only `on` and `off` parse; the first refusal is usage, then the binding, then the feed's
    // switch (an in-party binding that only DungeonSelfClear switched on answers disabled).
    // case: view_mode_and_refusal_order
    {
        bool on = false;
        CHECK(c::ParseViewMode("on", on) && on);
        CHECK(c::ParseViewMode("off", on) && !on);
        CHECK(!c::ParseViewMode("ON", on));       // the handler lower-cases the word
        CHECK(!c::ParseViewMode("", on));
        CHECK(!c::ParseViewMode("status", on));
        c::RC::FeatureGates gates;
        gates.remoteCommander = true;
        CHECK(c::JudgeView(true, true, gates) == c::ViewRefusal::None);
        CHECK(c::JudgeView(false, true, gates) == c::ViewRefusal::Usage);
        CHECK(c::JudgeView(true, false, gates) == c::ViewRefusal::NotBound);
        c::RC::FeatureGates off;
        off.dungeonSelfClear = true;             // a binding the in-party switch allows, without the remote commander
        CHECK(c::JudgeView(true, true, off) == c::ViewRefusal::Disabled);
        CHECK(c::JudgeView(false, false, off) == c::ViewRefusal::Usage);      // usage first
        CHECK(c::JudgeView(true, false, off) == c::ViewRefusal::NotBound);    // the binding before the switch
        CHECK(std::string(c::ViewRefusalCode(c::ViewRefusal::None)).empty());
        CHECK(std::string(c::ViewRefusalCode(c::ViewRefusal::Usage)) == "usage");
        CHECK(std::string(c::ViewRefusalCode(c::ViewRefusal::NotBound)) == "not-bound");
        CHECK(std::string(c::ViewRefusalCode(c::ViewRefusal::Disabled)) == "disabled");
        CHECK(c::ViewRefusalText(c::ViewRefusal::Usage) == ".bot commander view on|off");
        CHECK(c::ViewRefusalText(c::ViewRefusal::NotBound).find("bind") != std::string::npos);
        CHECK(c::ViewRefusalText(c::ViewRefusal::Disabled).find("AiPlayerbot.RemoteCommander") != std::string::npos);
    }

    // `bind party`: the lead is the named bot, else the one bot that can tank; none or several are refused, never guessed.
    // case: party_lead_pick
    {
        std::vector<c::LeadCandidate> const one = { { "Mheal", false }, { "Mtank", true }, { "Mdps1", false } };
        c::LeadPick pick = c::PickPartyLead(one, "");
        CHECK(pick.code.empty() && pick.index == 1);
        pick = c::PickPartyLead(one, "mdps1");                   // named, any case, need not tank
        CHECK(pick.code.empty() && pick.index == 2);
        pick = c::PickPartyLead(one, "Nobody");
        CHECK(pick.code == "not-in-party" && pick.text.find("Nobody") != std::string::npos);
        pick = c::PickPartyLead({}, "");
        CHECK(pick.code == "no-bots");
        pick = c::PickPartyLead({ { "Mheal", false }, { "Mdps1", false } }, "");
        CHECK(pick.code == "party-no-tank" && pick.text.find("bind party <Bot>") != std::string::npos);
        std::vector<c::LeadCandidate> const two = { { "Mtank", true }, { "Mheal", false }, { "Mbear", true } };
        pick = c::PickPartyLead(two, "");
        CHECK(pick.code == "party-tanks");
        CHECK(pick.text.find("Mtank and Mbear can both tank") != std::string::npos);
        pick = c::PickPartyLead(two, "Mbear");                   // a name settles two tanks
        CHECK(pick.code.empty() && pick.index == 2);
        std::vector<c::LeadCandidate> const three = { { "A", true }, { "B", true }, { "C", true } };
        c::LeadPick const many = c::PickPartyLead(three, "");
        CHECK(many.code == "party-tanks" && many.text.find("A, B and C can all tank") != std::string::npos);   // three or more: same code
        // A party bot out of the world: never picked, never counted as a tank, and naming it says where it is, not "not in your party".
        std::vector<c::LeadCandidate> const away = { { "Mtank", true, true }, { "Gone", true, false }, { "Mheal", false, true } };
        pick = c::PickPartyLead(away, "");
        CHECK(pick.code.empty() && pick.index == 0);             // the offline tank does not make two
        pick = c::PickPartyLead(away, "gone");
        CHECK(pick.code == "party-lead-offline" && pick.text.find("Gone is in your party but not in the world") != std::string::npos);
        CHECK(c::PickPartyLead({ { "Gone", true, false } }, "").code == "no-bots");
    }

    // The party form stands with the caller OR the lead bot leading; the plain inparty form still needs the caller.
    // case: party_bind_leader_rule
    {
        c::BindFacts f = InParty();
        f.partyWord = true;
        f.callerLeadsParty = false;
        f.leadLeadsParty = true;
        CHECK(c::JudgeBind(f).refusal == c::BindRefusal::None);
        f.leadLeadsParty = false;                                // a third member leads
        c::BindDecision const nobody = c::JudgeBind(f);
        CHECK(nobody.code == "not-leader" && nobody.text.find("must lead the party") != std::string::npos);
        f.partyWord = false;
        f.leadLeadsParty = true;
        CHECK(Refused(f, c::BindRefusal::NotLeader, "not-leader"));
    }

    // A start binds the party only when that start could run at all (#871 review: with DungeonSelfClear = 0 every start bound, was
    // refused `disabled` and released again).
    // case: auto_bind_gates
    {
        TortoiseBots::RemoteCommander::FeatureGates on;
        on.dungeonSelfClear = true;
        CHECK(c::AutoBindsParty("start", false, true, on));
        CHECK(!c::AutoBindsParty("status", false, true, on));      // other verbs never bind
        CHECK(!c::AutoBindsParty("start", true, true, on));        // already bound
        CHECK(!c::AutoBindsParty("start", false, false, on));      // no party
        TortoiseBots::RemoteCommander::FeatureGates remoteOnly;
        remoteOnly.remoteCommander = true;                         // the in-party bind is allowed, but no run may start
        CHECK(!c::AutoBindsParty("start", false, true, remoteOnly));
        CHECK(!c::AutoBindsParty("start", false, true, TortoiseBots::RemoteCommander::FeatureGates{}));
    }

    // DriveStart is the start handler's own sequence (TbPlayerCmdRun.cpp hands it the host's steps): every refusal after the start's own
    // bind releases that bind exactly once, with the quiet release (Release, never an unbind with a stay); a start on a binding the
    // player already had never releases it.
    // case: drive_start_paths
    {
        struct FakeOps
        {
            bool wordsOk = true;
            bool bindOk = true;
            bool readOk = true;
            TortoiseBots::RemoteCommander::BindingKind readKind = TortoiseBots::RemoteCommander::BindingKind::InParty;
            bool startOk = true;
            std::vector<std::string> calls;
            bool CheckWords() { calls.push_back("words"); return wordsOk; }
            bool BindParty() { calls.push_back("bind"); return bindOk; }
            bool ReadBinding(c::RunFacts& facts)
            {
                calls.push_back("read");
                facts.bound = readOk;
                facts.kind = readKind;
                return readOk;
            }
            void Refuse(c::RunDecision const& decision) { calls.push_back("refuse:" + decision.code); }
            void RefuseUnread() { calls.push_back("refuse:unread"); }
            bool Start(bool autoBound) { calls.push_back(autoBound ? "start:auto" : "start"); return startOk; }
            void Release() { calls.push_back("release"); }
        };
        auto facts = [](bool bound)
        {
            c::RunFacts f;
            f.gates.dungeonSelfClear = true;
            f.verb = "start";
            f.bound = bound;
            f.kind = TortoiseBots::RemoteCommander::BindingKind::InParty;
            return f;
        };
        auto seq = [](std::vector<std::string> const& calls)
        {
            std::string out;
            for (std::string const& call : calls)
                out += (out.empty() ? "" : " ") + call;
            return out;
        };

        FakeOps ok;
        CHECK(c::DriveStart(facts(false), true, ok) == c::StartPath::Started);
        CHECK(seq(ok.calls) == "words bind read start:auto");

        FakeOps typo;                                              // `.bot run start Deadmnes`: the words are refused before any bind
        typo.wordsOk = false;
        CHECK(c::DriveStart(facts(false), true, typo) == c::StartPath::WordsRefused);
        CHECK(seq(typo.calls) == "words");

        FakeOps notStarted;                                        // bound, then the run's own preflight refuses
        notStarted.startOk = false;
        CHECK(c::DriveStart(facts(false), true, notStarted) == c::StartPath::NotStarted);
        CHECK(seq(notStarted.calls) == "words bind read start:auto release");

        FakeOps bindRefused;                                       // two tanks: nothing was bound, nothing to release
        bindRefused.bindOk = false;
        CHECK(c::DriveStart(facts(false), true, bindRefused) == c::StartPath::BindRefused);
        CHECK(seq(bindRefused.calls) == "words bind");

        FakeOps unread;                                            // the bind answered ok but cannot be read back: released, not left
        unread.readOk = false;
        CHECK(c::DriveStart(facts(false), true, unread) == c::StartPath::BindUnread);
        CHECK(seq(unread.calls) == "words bind read refuse:unread release");

        FakeOps judgedOff;                                         // bound, then JudgeRun refuses: released after the answer
        judgedOff.readKind = TortoiseBots::RemoteCommander::BindingKind::Remote;          // Remote with RemoteCommander off: disabled
        CHECK(c::DriveStart(facts(false), true, judgedOff) == c::StartPath::Refused);
        CHECK(seq(judgedOff.calls) == "words bind read refuse:disabled release");

        FakeOps gatesOff;                                          // DungeonSelfClear = 0: no bind at all, one `disabled`
        c::RunFacts off = facts(false);
        off.gates.dungeonSelfClear = false;
        off.gates.remoteCommander = true;
        CHECK(c::DriveStart(off, true, gatesOff) == c::StartPath::Refused);
        CHECK(seq(gatesOff.calls) == "refuse:disabled");

        FakeOps alone;                                             // no party: no bind, `not-bound`
        CHECK(c::DriveStart(facts(false), false, alone) == c::StartPath::Refused);
        CHECK(seq(alone.calls) == "refuse:not-bound");

        FakeOps had;                                               // an existing binding: a refused start keeps it
        had.startOk = false;
        CHECK(c::DriveStart(facts(true), true, had) == c::StartPath::NotStarted);
        CHECK(seq(had.calls) == "start");
    }

    // case: auto_bind_release_text
    {
        CHECK(c::AutoBindReleaseText(false).find("released again") != std::string::npos);
        CHECK(c::AutoBindReleaseText(false).find("stay") == std::string::npos);
        CHECK(c::AutoBindReleaseText(true).find("could not be removed") != std::string::npos);
    }

    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
