// Standalone pure-policy tests for the addon server-side fixes:
//   g++ -std=c++17 -O1 -Wall -Wextra -Werror -I. -Iforever/src tools/test_1273_addon_server_policy.cpp -o /tmp/test_1273 && /tmp/test_1273
#include "ai/playerbot/policy/combat/MealSleepPolicy.h"
#include "forever/src/host/TbAddonActionsPure.h"
#include "forever/src/host/TbAddonRosterPure.h"
#include "forever/src/host/TbAddonVerbsPure.h"

#include <cstdio>
#include <string>
#include <vector>

namespace roster = TortoiseBots::roster;
namespace addonverbs = TortoiseBots::addonverbs;
namespace act = TortoiseBots::action;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main()
{
    // 1. Solo and BG transport verdict uses self-whisper while the addon channel is on.
    CHECK(roster::TransportVerdict(true, true, false) == "party");
    CHECK(roster::TransportVerdict(true, false, false) == "whisper");
    CHECK(roster::TransportVerdict(true, true, true) == "whisper");
    CHECK(roster::TransportVerdict(false, true, false) == "none");
    CHECK(roster::TransportVerdict(false, false, false) == "none");
    CHECK(roster::TransportLine("whisper") == "TBM:TRANSPORT|whisper");

    // 2. Every accepted player order verb wakes the bot (and stands active ones up).
    for (char const* verb : { "follow", "stay", "attack", "come", "guard", "pull", "pullback", "interrupt",
                              "free", "freemove", "flee", "stance", "engage", "rebuff", "focus", "stop",
                              "hold", "rest", "repair", "sell", "train", "release", "corpserun" })
        CHECK(ai::OrderWakesBot(verb));
    CHECK(!ai::OrderWakesBot(""));
    for (char const* verb : { "come", "guard", "pull", "interrupt", "freemove", "flee", "follow", "attack" })
        CHECK(ai::OrderStandsBot(verb));
    for (char const* verb : { "stay", "hold", "rest", "free" })
        CHECK(!ai::OrderStandsBot(verb));

    // 3. Dynamic feature capabilities reflect enabled switches.
    {
        std::vector<std::string> caps;
        addonverbs::AppendFeatureCaps(caps, false, false, false);
        CHECK(caps.empty());
        addonverbs::AppendFeatureCaps(caps, true, false, false);
        CHECK(caps.size() == 1 && caps[0] == "downtime");
        caps.clear();
        addonverbs::AppendFeatureCaps(caps, false, true, false);
        CHECK(caps.size() == 1 && caps[0] == "autogear");
        caps.clear();
        addonverbs::AppendFeatureCaps(caps, false, false, true);
        CHECK(caps.size() == 1 && caps[0] == "upkeep");
        caps.clear();
        addonverbs::AppendFeatureCaps(caps, true, true, true);
        CHECK(caps.size() == 3 && caps[0] == "downtime" && caps[1] == "autogear" && caps[2] == "upkeep");
    }

    // 4. Empty-scope and target-code refusal normalization.
    {
        act::ScopeRefusal const inRun = act::ClassifyEmptyScope(true, false);
        CHECK(inRun.code == "in-run" && !inRun.message.empty());
        act::ScopeRefusal const notAllowed = act::ClassifyEmptyScope(false, true);
        CHECK(notAllowed.code == "not-allowed" && !notAllowed.message.empty());
        act::ScopeRefusal const noBots = act::ClassifyEmptyScope(false, false);
        CHECK(noBots.code == "no-bots" && !noBots.message.empty());
        CHECK(act::NormalizeRefusalCode("target-not-found") == "no-target");
        CHECK(act::NormalizeRefusalCode("target-dead") == "dead-target");
        CHECK(act::NormalizeRefusalCode("no-party") == "no-party");
        CHECK(act::NormalizeRefusalCode("disabled") == "disabled");
    }

    if (g_fail == 0)
        std::printf("OK 1273 addon server policy: %d checks\n", g_checks);
    return g_fail == 0 ? 0 : 1;
}
