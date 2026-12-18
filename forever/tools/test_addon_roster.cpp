// Standalone test of the addon roster rule (forever/src/host/TbAddonRosterPure.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I forever/src forever/tools/test_addon_roster.cpp -o /tmp/test_addon_roster && /tmp/test_addon_roster
#include "host/TbAddonRosterPure.h"

#include <cstdio>
#include <string>
#include <vector>

namespace roster = TortoiseBots::roster;
namespace player = TortoiseBots::player;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

namespace
{
player::Caller Owner()
{
    player::Caller caller;
    caller.gm = false;
    caller.account = 42;
    caller.guid = 100;
    return caller;
}

player::BotFacts OwnBot()
{
    player::BotFacts bot;
    bot.isBot = true;
    bot.account = 42;
    bot.master = 100;
    return bot;
}
}

int main()
{
    // THE FAILING CASE the piece exists for: a roster row encodes TB's exact
    // field order, and the trailer order is VERSION, PROTO, LATEST, VERBS,
    // CAPS, TRANSPORT.
    // case: roster_row_field_order
    {
        roster::RosterRow row;
        row.guidLow = 7;
        row.name = "Pip";
        row.classId = 9;
        row.state = "online";
        row.grouped = true;
        row.location = "Stormwind";
        row.className = "Warlock";
        CHECK(roster::RosterLine(row) == "TBM:ROSTER|7|Pip|9|online|1|Stormwind|Warlock");
        CHECK(roster::RosterBegin(2) == "TBM:ROSTER_BEGIN|2");
        CHECK(roster::ProtoLine() == "TBM:PROTO|1|1");
        CHECK(roster::LatestLine("", "") == "TBM:LATEST|-|-");
        CHECK(roster::LatestLine("1.22.0", "") == "TBM:LATEST|1.22.0|-");
        CHECK(roster::LatestLine("", "2.4.1") == "TBM:LATEST|-|2.4.1");
        CHECK(roster::LatestLine("1.22.0", "2.4.1") == "TBM:LATEST|1.22.0|2.4.1");
        CHECK(roster::LatestLine("1|2", "a\nb") == "TBM:LATEST|1 2|a b");
    }

    // Wire fields are escaped like TB's ProtocolSafe: '|' CR LF become blanks,
    // empty becomes "-".
    // case: field_escaping
    {
        roster::RosterRow row;
        row.guidLow = 7;
        row.name = "a|b";
        row.classId = 1;
        row.state = "on\nline";
        row.grouped = false;
        row.location = "";
        row.className = "x\ry";
        CHECK(roster::RosterLine(row) == "TBM:ROSTER|7|a b|1|on line|0|-|x y");
    }

    // ALTBOTS joins the away names; ALTSUM carries one sentence per away alt
    // and END counts them, so the addon commits only a matching snapshot.
    // case: altsum_stream
    {
        CHECK(roster::AltBotsLine({}) == "TBM:ALTBOTS|");
        CHECK(roster::AltBotsLine({ "Pip", "Bob" }) == "TBM:ALTBOTS|Pip,Bob");
        roster::AltSumLine line{ "Pip", "Pip is away: grinding" };
        CHECK(roster::AltSumLineText(line) == "TBM:ALTSUM|Pip|Pip is away: grinding");
        CHECK(roster::AltSumEnd(1) == "TBM:ALTSUM_END|1");
    }

    // CLAIMED keeps TB's eleven-field order; BOTSTATE is name + move= fields.
    // case: claimed_botstate_shapes
    {
        roster::ClaimedRow row;
        row.guidLow = 9;
        row.name = "Pip";
        row.classId = 9;
        row.level = 60;
        row.state = "online";
        row.grouped = true;
        row.location = "Orgrimmar";
        row.gearLocked = 1;
        row.profs = "164:300;333:275";
        row.isAlt = 0;
        row.className = "Warlock";
        CHECK(roster::ClaimedLine(row) ==
            "TBM:CLAIMED|9|Pip|9|60|online|1|Orgrimmar|1|164:300;333:275|0|Warlock");
        CHECK(roster::ClaimedBegin(0) == "TBM:CLAIMED_BEGIN|0");
        CHECK(roster::BotStateBegin(1) == "TBM:BOTSTATE_BEGIN|1");
        CHECK(roster::BotStateText({ "Pip", "move=follow" }) == "TBM:BOTSTATE|Pip|move=follow");
    }

    // The claimed-row professions field is TB's ascending skillId:value list.
    // case: claimed_profs
    {
        CHECK(roster::ClaimedProfs({}) == "-");
        CHECK(roster::ClaimedProfs({ { 333, 165 } }) == "333:165");
        CHECK(roster::ClaimedProfs({ { 197, 140 }, { 333, 165 } }) == "197:140;333:165");
        CHECK(roster::ClaimedProfs({ { 333, 165 }, { 197, 140 } }) == "197:140;333:165");
        CHECK(roster::ClaimedProfs({ { 186, 245 }, { 182, 230 }, { 164, 237 } }) ==
            "164:237;182:230;186:245");
    }

    // TRANSPORT verdict: party for a grouped non-BG requester, whisper when
    // solo or in a BG group while the channel switch is on, none when off.
    // case: transport_verdict
    {
        using roster::TransportVerdict;
        CHECK(TransportVerdict(true, true, false) == "party");
        CHECK(TransportVerdict(false, true, false) == "none");
        CHECK(TransportVerdict(false, false, false) == "none");
        CHECK(TransportVerdict(true, false, false) == "whisper");
        CHECK(TransportVerdict(true, true, true) == "whisper");
        CHECK(roster::TransportLine("whisper") == "TBM:TRANSPORT|whisper");
        CHECK(roster::TransportLine("none") == "TBM:TRANSPORT|none");
    }

    // The CAPS line is the fixed claimed-roster token plus what the other
    // pieces advertised (sorted from the channel registry); "tb-gm" rides
    // along last only for a .tb-permitted requester, never from the registry.
    // case: verbs_caps_join
    {
        CHECK(roster::VerbsBegin(41) == "TBM:VERBS_BEGIN|41");
        CHECK(roster::VerbsBegin(0) == "TBM:VERBS_BEGIN|0");
        CHECK(std::string(roster::kVerbsEnd) == "TBM:VERBS_END");
        CHECK(roster::CapsLine(roster::CapsFor({}, false)) == "TBM:CAPS|claimed-roster,min-addon=1.1.0");
        CHECK(roster::MinAddonCap() == "min-addon=1.1.0");
        CHECK(roster::CapsLine(roster::CapsFor({}, true)) == "TBM:CAPS|claimed-roster,min-addon=1.1.0,tb-gm");
        CHECK(roster::CapsLine(roster::CapsFor({ "engage", "flee", "pull-seconds" }, false)) ==
            "TBM:CAPS|claimed-roster,min-addon=1.1.0,engage,flee,pull-seconds");
        CHECK(roster::CapsLine(roster::CapsFor({ "engage", "flee", "pull-seconds" }, true)) ==
            "TBM:CAPS|claimed-roster,min-addon=1.1.0,engage,flee,pull-seconds,tb-gm");
        CHECK(roster::JoinTokens({}) == "");
    }

    // The VERBS list outgrew one 255-byte addon message (the channel truncates
    // longer lines mid-token), so it rides counted like ROSTER: BEGIN total,
    // whole-token chunks, END. A short list stays one line.
    // case: verbs_stream
    {
        std::vector<std::string> const verbs = { "action", "action:attack", "action:follow", "add", "alts",
            "autogear", "features", "list", "logout", "maintenance", "remove", "revive", "roster", "run", "run:here",
            "run:list", "run:status", "summon", "who" };
        std::vector<std::string> chunks = roster::VerbsChunks(verbs);
        CHECK(chunks.size() == 1);
        CHECK(chunks.front() == "TBM:VERBS|action,action:attack,action:follow,add,alts,autogear,features,list,"
            "logout,maintenance,remove,revive,roster,run,run:here,run:list,run:status,summon,who");
        // The live forty-token list spans several lines, each within the cap,
        // and the chunks rejoin to the full list with no token split.
        std::vector<std::string> many;
        for (int i = 0; i < 40; ++i)
            many.push_back("action:intent" + std::to_string(i) + "xx");
        std::vector<std::string> wide = roster::VerbsChunks(many);
        CHECK(wide.size() > 1);
        std::string rejoined;
        for (std::string const& chunk : wide)
        {
            CHECK(chunk.size() <= 255);
            CHECK(chunk.compare(0, 10, "TBM:VERBS|") == 0);
            rejoined += (rejoined.empty() ? "" : ",") + chunk.substr(10);
        }
        CHECK(rejoined == roster::JoinTokens(many));
        // Empty set: BEGIN|0, one empty chunk, END commits the empty set.
        std::vector<std::string> none = roster::VerbsChunks({});
        CHECK(none.size() == 1 && none.front() == "TBM:VERBS|");
    }

    // The move= word stays inside the vocabulary TB's clients render.
    // case: bot_move_word
    {
        roster::MoveState move;
        move.following = true;
        CHECK(roster::BotMoveWord(move) == "follow");
        move = {};
        move.staying = true;
        CHECK(roster::BotMoveWord(move) == "stay");
        move = {};
        move.guarding = true;
        CHECK(roster::BotMoveWord(move) == "guard");
        move = {};
        move.free = true;
        CHECK(roster::BotMoveWord(move) == "free");
        move = {};
        move.freeBot = true;
        CHECK(roster::BotMoveWord(move) == "free");
        move = {};
        move.passive = true;
        move.following = true;
        CHECK(roster::BotMoveWord(move) == "flee");
        move = {};
        CHECK(roster::BotMoveWord(move) == "custom");
        CHECK(roster::RosterStateOf(true) == "online");
        CHECK(roster::RosterStateOf(false) == "offline");
        CHECK(roster::RosterStateOf(false, true) == "starting");
        CHECK(roster::RosterStateOf(true, false, true) == "removing");
        CHECK(roster::RosterStateOf(true, true, true) == "removing");   // a requested logout wins over a load
        CHECK(roster::VersionLine("abc") == "TBM:VERSION|abc");
    }

    // The roster shows exactly what `.bot who` shows: the owner's bots, the
    // caller's mastered/commanded/led bots, never the GM's realm-wide pool.
    // case: roster_visible_matches_who
    {
        player::Caller owner = Owner();
        CHECK(roster::RosterVisible(owner, OwnBot()));
        player::BotFacts mastered;
        mastered.isBot = true;
        mastered.account = 99;
        mastered.master = 100;
        CHECK(roster::RosterVisible(owner, mastered));
        player::BotFacts commanded = mastered;
        commanded.master = 0;
        commanded.commandedByCaller = true;
        CHECK(roster::RosterVisible(owner, commanded));
        player::BotFacts led = mastered;
        led.master = 0;
        led.groupLeader = 100;
        led.leaderIsBot = false;
        CHECK(roster::RosterVisible(owner, led));
        player::BotFacts botLed = led;
        botLed.leaderIsBot = true;
        CHECK(!roster::RosterVisible(owner, botLed));
        player::BotFacts stranger = mastered;
        stranger.master = 0;
        CHECK(!roster::RosterVisible(owner, stranger));
        player::BotFacts notBot;
        CHECK(!roster::RosterVisible(owner, notBot));
        // A GM sees what a player sees: no `all` widening over the addon.
        player::Caller gm = owner;
        gm.gm = true;
        CHECK(roster::RosterVisible(gm, OwnBot()));
        CHECK(!roster::RosterVisible(gm, stranger));
        // A zero account never matches, even against zero.
        player::Caller nobody;
        player::BotFacts unknown = mastered;
        unknown.account = 0;
        unknown.master = 0;
        CHECK(!roster::RosterVisible(nobody, unknown));
    }

    if (g_fail == 0)
        std::printf("OK addon roster pure: %d checks\n", g_checks);
    return g_fail == 0 ? 0 : 1;
}
