// Non-GM `.tb` chat entry (TBF #1292): the core calls PlayerScript::OnCommand before the command table's RBAC check
// (Chat.cpp:182-210), the same hook `.bot` (TbPlayerCmd.cpp) and `.tb los` (TbLosQuery.cpp) use. A session without
// RBAC_PERM_COMMAND_GM is claimed for every `.tb` word: the player subset (order, role, lfg self, party read-out, master,
// pet order) is scope-checked with the same player::Decide facts as the addon player path and then handed to the
// existing handler unchanged; every other word answers one clear GM-only line instead of falling through to chat.
#include "host/player/TbTbPlayerCmd.h"
#include "host/player/TbTbPlayerScopePure.h"

#include "host/TbH3.h"
#include "host/TbHostLfgFill.h"
#include "host/TbLosQuery.h"
#include "host/TbPet.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "host/cmd/TbTestTargetPure.h"
#include "host/player/TbPlayerCmd.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/HireLifecycle.h"

#endif

#include "Chat.h"
#include "Player.h"
#include "RBAC.h"
#include "ScriptMgr.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace tbplayer
{
namespace
{
using namespace player;

void Refuse(ChatHandler& handler, std::string_view subcommand, TbScopeResult const& result)
{
    handler.SendSysMessage(TbScopeRefusalLine(subcommand, result));
    handler.SetSentErrorMessage(true);
}

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

// The `.bot` ownership facts (TbPlayerAuthPure Decide, Tier::Tactical) plus the extra facts that give the refusal its code.
TbBotCheck CheckOf(Player* sender, Player* bot)
{
    TbBotCheck check;
    if (!bot)
        return check;
    check.name = bot->GetName();
    if (!h3::IsHostBot(bot))
    {
        check.verdict = Verdict::NotABot;
        return check;
    }
    ObjectGuid const guid = bot->GetGUID();
    check.verdict = CallerVerdict(sender, bot, Tier::Tactical);
    check.poolUnowned = BotMgr::Instance().IsPoolBot(guid) && !BotMgr::Instance().IsOwnedBot(guid) &&
        !HireLifecycle::Instance().IsHired(guid) && !ClaimLifecycle::Instance().IsClaimed(std::uint32_t(guid.GetCounter()));
    ObjectGuid const binding = h3::CommanderGuid(guid);
    ObjectGuid const master = BotMgr::Instance().MasterOf(guid);
    check.foreignCommander = (!binding.IsEmpty() && binding != sender->GetGUID()) ||
        (!master.IsEmpty() && !BotMgr::Instance().IsBot(master) && master != sender->GetGUID());
    return check;
}

void AddBots(std::vector<TbBotCheck>& checks, Player* sender, std::vector<Player*> const& bots, Player* skip = nullptr)
{
    for (Player* bot : bots)
        if (bot && bot != skip)
            checks.push_back(CheckOf(sender, bot));
}

// True when the player-level scope allows the command; otherwise it has answered with the refusal line.
bool ScopeAllows(Player* player, ChatHandler& handler, TbVerb verb, std::string_view word, std::string_view rest)
{
    TbScopeInput input;
    input.subcommand = std::string(word);

    if (verb == TbVerb::Lfg)
    {
        h3::Words const args = h3::Split(rest);
        if (args.w.size() >= 2 && h3::Lower(args.w[0]) == "status" && h3::Lower(args.w[1]) != h3::Lower(player->GetName()))
        {
            Refuse(handler, word, RefuseScope("not-yours", ".tb lfg status shows your own queue entry; another player's entry is GameMaster-only"));
            return false;
        }
        return true;
    }

    if (verb == TbVerb::Party)
    {
        h3::Words const args = h3::Split(rest);
        if (args.w.size() > 1)
        {
            Refuse(handler, word, RefuseScope("gm-only", "forming a party with .tb party is GameMaster-only; use .bot invite <bot> or .bot add"));
            return false;
        }
        if (args.w.empty())
            return true;
        Player* leader = h3::FindOnline(args.w[0]);
        if (!leader)
            return true;   // the handler answers no-such-player
        if (!h3::IsHostBot(leader) && leader != player)
        {
            input.foreignLead = true;
            input.leaderName = leader->GetName();
        }
        else if (h3::IsHostBot(leader))
            input.bots.push_back(CheckOf(player, leader));
        TbScopeResult const result = JudgeTbScope(input);
        if (!result.allowed)
        {
            Refuse(handler, word, result);
            return false;
        }
        return true;
    }

    h3::Words const args = h3::Split(rest);
    size_t pos = 0;
    bool const partyWord = !args.w.empty() && h3::Lower(args.w[0]) == "party";
    Player* const partyNext = partyWord && args.w.size() >= 2 ? h3::FindOnline(args.w[1]) : nullptr;

    if (verb == TbVerb::Pet)
    {
        if (args.w.size() >= 2 && h3::Lower(args.w[1]) != "order")
        {
            Refuse(handler, word, RefuseScope("gm-only", ".tb pet " + h3::Lower(args.w[1]) +
                " is GameMaster-only; players may use .tb pet <bot> order <word>"));
            return false;
        }
        if (args.w.empty())
            return true;
        h3::Address const who = h3::ResolveAddress(args, pos, player, false, false, false);
        if (who.ok())
            AddBots(input.bots, player, who.bots);
    }
    else if (verb == TbVerb::Order)
    {
        if (args.w.empty())
            return true;
        bool const leaderFollows = partyNext != nullptr;
        h3::Address const who = h3::ResolveAddress(args, pos, player, leaderFollows, false, false);
        if (who.ok())
        {
            if (who.leader && !h3::IsHostBot(who.leader) && who.leader != player)
            {
                input.foreignLead = true;
                input.leaderName = who.leader->GetName();
            }
            AddBots(input.bots, player, who.bots);
        }
    }
    else if (verb == TbVerb::Role)
    {
        if (args.w.empty() || h3::target::IsRoleWord(h3::Lower(args.w[0])))
            return true;   // the handler's self form
        bool const leaderFollows = args.w.size() >= 3 && partyWord;
        h3::Address const who = h3::ResolveAddress(args, pos, player, leaderFollows, true, false);
        if (who.ok())
        {
            if (who.leader && !h3::IsHostBot(who.leader) && who.leader != player)
            {
                input.foreignLead = true;
                input.leaderName = who.leader->GetName();
            }
            AddBots(input.bots, player, who.bots, player);
        }
    }
    else if (verb == TbVerb::Master)
    {
        if (args.w.empty())
            return true;
        bool const leaderFollows = args.w.size() >= 3 && partyWord;
        h3::Address const who = h3::ResolveAddress(args, pos, player, leaderFollows, false, false);
        if (who.ok())
        {
            if (who.leader && !h3::IsHostBot(who.leader) && who.leader != player)
            {
                input.foreignLead = true;
                input.leaderName = who.leader->GetName();
            }
            AddBots(input.bots, player, who.bots);
        }
        if (pos < args.w.size() && h3::Lower(args.w[pos]) != "none")
        {
            Player* commander = h3::FindOnline(args.w[pos]);
            if (commander && h3::IsHostBot(commander))
                input.bots.push_back(CheckOf(player, commander));
            else if (commander && commander != player)
            {
                input.foreignLead = true;
                input.leaderName = commander->GetName();
            }
        }
    }

    TbScopeResult const result = JudgeTbScope(input);
    if (!result.allowed)
    {
        Refuse(handler, word, result);
        return false;
    }
    return true;
}

#endif

class tortoisebots_tb_player : public PlayerScript
{
public:
    tortoisebots_tb_player() : PlayerScript("tortoisebots_tb_player") { }

    bool OnCommand(Player* player, std::string_view command) override
    {
        if (!player || !player->GetSession())
            return false;
        WorldSession* session = player->GetSession();
        // The same test the core's command table applies to every `.tb` row (RBAC_PERM_COMMAND_GM), not the session's
        // security level: `account set gmlevel` updates the RBAC data of an online session but not WorldSession::_security,
        // so a level check would let a demoted session fall through to chat again.
        if (session->HasPermission(rbac::RBAC_PERM_COMMAND_GM))
            return false;   // GameMaster and console keep the core command table path
        std::string_view tail;
        if (!ClaimsTbCommand(command, tail))
            return false;
        std::string_view word;
        std::string_view rest;
        SplitTbWord(tail, word, rest);
        TbVerb const verb = ParseTbVerb(word);
        ChatHandler handler(session);
        if (verb == TbVerb::Help)
        {
            for (std::string const& line : TbPlayerHelpLines())
                handler.SendSysMessage(line);
            return true;
        }
        if (verb == TbVerb::GmOnly)
        {
            handler.SendSysMessage(TbGmOnlyReply(word));
            handler.SetSentErrorMessage(true);
            return true;
        }
        if (verb == TbVerb::Los)
        {
            Trinity::ChatCommands::Tail args;
            args = rest;
            TortoiseBots::losq::HandleLos(&handler, args);
            return true;
        }
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        if (!ScopeAllows(player, handler, verb, word, rest))
            return true;
#endif
        Trinity::ChatCommands::Tail args;
        args = rest;
        switch (verb)
        {
            case TbVerb::Order:  TortoiseBots::h3::HandleOrder(&handler, args); break;
            case TbVerb::Role:   TortoiseBots::h3::HandleRole(&handler, args); break;
            case TbVerb::Lfg:    TortoiseBots::lfg::HandleLfg(&handler, args); break;
            case TbVerb::Party:  TortoiseBots::h3::HandleParty(&handler, args); break;
            case TbVerb::Master: TortoiseBots::h3::HandleMaster(&handler, args); break;
            case TbVerb::Pet:    TortoiseBots::p11::HandlePet(&handler, args); break;
            default: break;
        }
        return true;
    }
};
}

void AddScripts()
{
    new tortoisebots_tb_player();
}
}
}
