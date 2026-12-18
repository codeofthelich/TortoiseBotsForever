// The non-GM `.tb` path without the core (TBF #1292): which `.tb` words a player may type, the GM-only reply, and the
// scope rule over the addressed bots. No core header and no legacy type; tested standalone by
// forever/tools/test_tb_scope.cpp. The host half is forever/src/host/player/TbTbPlayerCmd.cpp (PlayerScript::OnCommand),
// which reads the live verdicts with player::CallerVerdict (TbPlayerAuthPure.h Decide, Tier::Tactical).
#pragma once

#include "host/player/TbPlayerAuthPure.h"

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
// The `.tb` subcommands a non-GM player may use. `Los` keeps its own hook (TbLosQuery.cpp) and is passed through here;
// `GmOnly` is every other word (one clear reply, never a silent self-whisper).
enum class TbVerb
{
    None,
    Order,
    Role,
    Lfg,
    Party,
    Master,
    Pet,
    Help,
    Los,
    GmOnly,
};

inline std::string TbLowerWord(std::string_view word)
{
    std::string out;
    out.reserve(word.size());
    for (char c : word)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

// Claims the leading `tb` word of a command text (case-insensitive, followed by a space or the end) and returns
// everything after it with leading blanks dropped. The core calls PlayerScript::OnCommand with the text after `.`.
inline bool ClaimsTbCommand(std::string_view text, std::string_view& tail)
{
    tail = {};
    std::size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    std::string_view const word = text.substr(i);
    if (word.size() < 2)
        return false;
    if (std::tolower(static_cast<unsigned char>(word[0])) != 't' ||
        std::tolower(static_cast<unsigned char>(word[1])) != 'b')
        return false;
    if (word.size() > 2 && !std::isspace(static_cast<unsigned char>(word[2])))
        return false;
    tail = word.substr(2);
    while (!tail.empty() && std::isspace(static_cast<unsigned char>(tail.front())))
        tail.remove_prefix(1);
    return true;
}

// Splits the first word and the rest (leading blanks dropped).
inline void SplitTbWord(std::string_view text, std::string_view& word, std::string_view& rest)
{
    std::size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    std::size_t const start = i;
    while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    word = text.substr(start, i - start);
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    rest = text.substr(i);
}

inline TbVerb ParseTbVerb(std::string_view word)
{
    std::string const w = TbLowerWord(word);
    if (w.empty() || w == "help")
        return TbVerb::Help;
    if (w == "order")
        return TbVerb::Order;
    if (w == "role")
        return TbVerb::Role;
    if (w == "lfg")
        return TbVerb::Lfg;
    if (w == "party")
        return TbVerb::Party;
    if (w == "master")
        return TbVerb::Master;
    if (w == "pet")
        return TbVerb::Pet;
    if (w == "los")
        return TbVerb::Los;
    return TbVerb::GmOnly;
}

inline std::vector<std::string> TbPlayerHelpLines()
{
    return {
        "TortoiseBots: .tb help: .tb order <bot|party [leader]> <verb> [arg] - order your party's bots, or the bots you master or command",
        "TortoiseBots: .tb role <bot|party> <tank|healer|dps|none> - set a bot's role",
        "TortoiseBots: .tb lfg join <dungeon id> <tank|healer|dps> | status | leave - the dungeon fill for your own character",
        "TortoiseBots: .tb party <leader> - read your party (forming a party is GameMaster-only)",
        "TortoiseBots: .tb master <bot|party> <your character|none> - bind or release your own bots",
        "TortoiseBots: .tb pet <bot> order <autocast <spell>|aggressive|defensive|passive|follow|stay> - order your bot's pet",
        "TortoiseBots: .tb other words are GameMaster-only; .bot help lists the .bot commands.",
    };
}

inline std::string TbGmOnlyReply(std::string_view word)
{
    std::string const w = TbLowerWord(word);
    return "TortoiseBots: .tb " + (w.empty() ? std::string("(no subcommand)") : w) +
        ": GameMaster-only; use .bot or .tb order for your own bots (update the TBF Manager addon)";
}

// One addressed bot's answer: the verdict of player::Decide(Tier::Tactical) with the host's extra facts that give the
// refusal its clear code. A GM (or the console) always passes in the player-level surface.
struct TbBotCheck
{
    std::string name;
    Verdict verdict = Verdict::NotYours;
    bool poolUnowned = false;       // BotMgr::IsPoolBot and not owned/hired/claimed (FactsOf poolUnowned)
    bool foreignCommander = false;  // bound to another commander, or mastered by another real player
};

struct TbScopeInput
{
    bool gm = false;
    bool console = false;
    std::string subcommand;         // the `.tb` word (for a refusal line's context)
    std::vector<TbBotCheck> bots;   // every addressed host bot; empty = no bot addressed (self-only form)
    bool foreignLead = false;       // the named real player/party leader is not the caller
    std::string leaderName;
};

struct TbScopeResult
{
    bool allowed = true;
    std::string code;
    std::string text;
};

inline TbScopeResult RefuseScope(char const* code, std::string text)
{
    return TbScopeResult{ false, code, std::move(text) };
}

// The player-level scope rule: GM/console always pass; otherwise every addressed bot must pass the `.bot` Tactical
// ownership rule (owner, master, commander, own party), and a named leader must be the caller's own party. A refusal
// names the first offending bot (or the foreign leader) with a clear code and text.
inline TbScopeResult JudgeTbScope(TbScopeInput const& in)
{
    if (in.gm || in.console)
        return {};
    if (in.foreignLead)
        return RefuseScope("foreign-lead", in.leaderName + " is another player's party or character; only its owner or a GameMaster may address it");
    for (TbBotCheck const& bot : in.bots)
    {
        std::string const name = bot.name.empty() ? std::string("that bot") : bot.name;
        switch (bot.verdict)
        {
            case Verdict::Allowed:
                continue;
            case Verdict::NotABot:
                return RefuseScope("not-a-bot", name + " is not a logged-in host bot");
            case Verdict::NotYours:
                if (bot.foreignCommander)
                    return RefuseScope("foreign-bot", name + " is owned by another commander");
                if (bot.poolUnowned)
                    return RefuseScope("pool-bot", name + " is a pool bot; only a GameMaster may order it");
                return RefuseScope("not-yours", name + " is not in your party and you do not master or command it");
            case Verdict::InRun:
                return RefuseScope("in-run", name + " is in a running dungeon run; pause it first");
        }
    }
    return {};
}

// The reply line a refused player-level `.tb` command prints: the same shape as the `.tb` handlers' Fail.
inline std::string TbScopeRefusalLine(std::string_view subcommand, TbScopeResult const& result)
{
    return "TortoiseBots: " + std::string(subcommand.empty() ? "tb" : subcommand) + ": refused " + result.code + ": " + result.text;
}
}
}
