// Standalone test of the player-level `.tb` policy (forever/src/host/player/TbTbPlayerScopePure.h, TBF #1292):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. -I forever/src forever/tools/test_tb_scope.cpp -o /tmp/test_tb_scope
#include "forever/src/host/player/TbTbPlayerScopePure.h"

#include <cstdio>
#include <string>
#include <string_view>

namespace p = TortoiseBots::player;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static p::TbBotCheck Bot(char const* name, p::Verdict verdict = p::Verdict::Allowed)
{
    p::TbBotCheck check;
    check.name = name;
    check.verdict = verdict;
    return check;
}

int main()
{
    // Claim: only a whole `tb` first word; the tail is everything after it.
    {
        std::string_view tail;
        CHECK(p::ClaimsTbCommand("tb order party Wayne attack my", tail));
        CHECK(tail == "order party Wayne attack my");
        CHECK(p::ClaimsTbCommand("TB", tail));
        CHECK(tail.empty());
        CHECK(!p::ClaimsTbCommand("tbx order", tail));
        CHECK(!p::ClaimsTbCommand("bot order", tail));
    }

    // Verb map: the player subset, help/empty, los passthrough, and everything else GM-only.
    {
        CHECK(p::ParseTbVerb("order") == p::TbVerb::Order);
        CHECK(p::ParseTbVerb("ROLE") == p::TbVerb::Role);
        CHECK(p::ParseTbVerb("lfg") == p::TbVerb::Lfg);
        CHECK(p::ParseTbVerb("party") == p::TbVerb::Party);
        CHECK(p::ParseTbVerb("master") == p::TbVerb::Master);
        CHECK(p::ParseTbVerb("pet") == p::TbVerb::Pet);
        CHECK(p::ParseTbVerb("help") == p::TbVerb::Help);
        CHECK(p::ParseTbVerb("") == p::TbVerb::Help);
        CHECK(p::ParseTbVerb("los") == p::TbVerb::Los);
        for (char const* word : { "kill", "hurt", "level", "additem", "tele", "pool", "plan", "trace" })
            CHECK(p::ParseTbVerb(word) == p::TbVerb::GmOnly);
        CHECK(p::TbGmOnlyReply("kill").find("GameMaster-only") != std::string::npos);
        CHECK(p::TbGmOnlyReply("kill").find(".tb order") != std::string::npos);
        CHECK(p::TbGmOnlyReply("kill").find("addon") != std::string::npos);
        CHECK(!p::TbPlayerHelpLines().empty());
    }

    // GM: always allowed, even for another player's bot or a pool bot.
    {
        p::TbScopeInput in;
        in.gm = true;
        in.subcommand = "order";
        p::TbBotCheck foreign = Bot("Other", p::Verdict::NotYours);
        foreign.foreignCommander = true;
        p::TbBotCheck pool = Bot("Pool", p::Verdict::NotYours);
        pool.poolUnowned = true;
        in.bots = { foreign, pool };
        in.foreignLead = true;
        CHECK(p::JudgeTbScope(in).allowed);
    }

    // Console: allowed too.
    {
        p::TbScopeInput in;
        in.console = true;
        in.bots = { Bot("Pool", p::Verdict::NotYours) };
        CHECK(p::JudgeTbScope(in).allowed);
    }

    // Own party bot (Decide Tactical allowed) passes.
    {
        p::TbScopeInput in;
        in.subcommand = "order";
        in.bots = { Bot("PartyBot", p::Verdict::Allowed) };
        p::TbScopeResult const result = p::JudgeTbScope(in);
        CHECK(result.allowed);
        CHECK(result.code.empty());
    }

    // Another player's bot is refused with a clear message.
    {
        p::TbScopeInput in;
        in.subcommand = "order";
        in.bots = { Bot("OtherAlt", p::Verdict::NotYours) };
        p::TbScopeResult const result = p::JudgeTbScope(in);
        CHECK(!result.allowed);
        CHECK(result.code == "not-yours");
        CHECK(result.text.find("OtherAlt") != std::string::npos);
        CHECK(result.text.find("not in your party") != std::string::npos);
    }

    // A bot bound to another commander is named as such.
    {
        p::TbScopeInput in;
        in.subcommand = "order";
        p::TbBotCheck bot = Bot("OtherCmdBot", p::Verdict::NotYours);
        bot.foreignCommander = true;
        in.bots = { bot };
        p::TbScopeResult const result = p::JudgeTbScope(in);
        CHECK(!result.allowed);
        CHECK(result.code == "foreign-bot");
        CHECK(result.text.find("owned by another commander") != std::string::npos);
    }

    // A pool bot nobody owns is refused as pool-bot.
    {
        p::TbScopeInput in;
        in.subcommand = "order";
        p::TbBotCheck bot = Bot("PoolBot", p::Verdict::NotYours);
        bot.poolUnowned = true;
        in.bots = { bot };
        p::TbScopeResult const result = p::JudgeTbScope(in);
        CHECK(!result.allowed);
        CHECK(result.code == "pool-bot");
        CHECK(result.text.find("PoolBot") != std::string::npos);
        CHECK(result.text.find("pool bot") != std::string::npos);
        CHECK(result.text.find("GameMaster") != std::string::npos);
    }

    // A pool bot in the caller's own party passes (Decide Tactical allowed first): the LFG fill case.
    {
        p::TbScopeInput in;
        in.subcommand = "order";
        p::TbBotCheck bot = Bot("FillBot", p::Verdict::Allowed);
        bot.poolUnowned = true;
        in.bots = { bot };
        CHECK(p::JudgeTbScope(in).allowed);
    }

    // In-run and non-bot verdicts keep their own codes.
    {
        p::TbScopeInput run;
        run.bots = { Bot("RunBot", p::Verdict::InRun) };
        p::TbScopeResult const a = p::JudgeTbScope(run);
        CHECK(!a.allowed && a.code == "in-run");
        p::TbScopeInput notBot;
        notBot.bots = { Bot("Human", p::Verdict::NotABot) };
        p::TbScopeResult const b = p::JudgeTbScope(notBot);
        CHECK(!b.allowed && b.code == "not-a-bot");
    }

    // Another player's party/character leader is refused before any bot is named.
    {
        p::TbScopeInput in;
        in.subcommand = "party";
        in.foreignLead = true;
        in.leaderName = "Wayne";
        p::TbScopeResult const result = p::JudgeTbScope(in);
        CHECK(!result.allowed);
        CHECK(result.code == "foreign-lead");
        CHECK(result.text.find("Wayne") != std::string::npos);
        CHECK(result.text.find("another player") != std::string::npos);
    }

    // The first offending bot is reported; the refusal line carries subcommand, code and text.
    {
        p::TbScopeInput in;
        in.subcommand = "order";
        p::TbBotCheck pool = Bot("Second", p::Verdict::NotYours);
        pool.poolUnowned = true;
        in.bots = { Bot("First", p::Verdict::Allowed), pool };
        p::TbScopeResult const result = p::JudgeTbScope(in);
        CHECK(!result.allowed);
        CHECK(result.code == "pool-bot");
        CHECK(result.text.find("Second") != std::string::npos);
        std::string const line = p::TbScopeRefusalLine("order", result);
        CHECK(line.find("TortoiseBots: order: refused pool-bot:") == 0);
    }

    // No addressed bot (self-only form) passes the bot scope.
    {
        p::TbScopeInput in;
        in.subcommand = "role";
        CHECK(p::JudgeTbScope(in).allowed);
    }

    std::printf("test_tb_scope: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
