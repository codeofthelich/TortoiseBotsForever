// Standalone policy check for `.tb pool purse fix [dry]` (ai/playerbot/policy/world/PoolPurseFixPolicy.h).
// Build: g++ -std=c++17 -Wall -Wextra -I. tools/test_pool_purse_fix_policy.cpp -o /tmp/t
#include "ai/playerbot/policy/world/PoolPurseFixPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots;
using namespace TortoiseBots::world;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

int main()
{
    // Command words: `fix` applies, `fix dry` previews, anything else is refused.
    CHECK(ParsePoolPurseCommand({ "fix" }) == PoolPurseCommand::Fix);
    CHECK(ParsePoolPurseCommand({ "FIX" }) == PoolPurseCommand::Fix);
    CHECK(ParsePoolPurseCommand({ "fix", "dry" }) == PoolPurseCommand::FixDry);
    CHECK(ParsePoolPurseCommand({ "fix", "DRY" }) == PoolPurseCommand::FixDry);
    CHECK(ParsePoolPurseCommand({}) == PoolPurseCommand::Invalid);
    CHECK(ParsePoolPurseCommand({ "dry" }) == PoolPurseCommand::Invalid);
    CHECK(ParsePoolPurseCommand({ "fix", "confirm" }) == PoolPurseCommand::Invalid);
    CHECK(ParsePoolPurseCommand({ "fix", "dry", "now" }) == PoolPurseCommand::Invalid);

    std::vector<StartingPursePoint> const curve = DefaultStartingPurseCurve();
    std::uint32_t const spread = kDefaultStartingPurseSpreadPercent;

    // A plain pool bot over the upper bound is clamped to it (level 45 base 90g, upper 135g with +/-50%).
    PoolPurseFixFacts rich;
    rich.poolCharacter = true;
    rich.level = 45;
    rich.money = 25505ULL * 10000ULL;
    std::uint64_t const upper45 = 90ULL * 10000ULL * 150ULL / 100ULL;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, spread);
        CHECK(d.eligible);
        CHECK(d.clamp);
        CHECK(d.upperBoundCopper == upper45);
        CHECK(d.newMoney == d.upperBoundCopper);
        CHECK(d.removedCopper == rich.money - d.upperBoundCopper);
    }

    // At the bound or below it is a plain pool bot but nothing changes.
    std::uint64_t const untouched[] = { 0, 500000, upper45 };
    for (std::uint64_t money : untouched)
    {
        rich.money = money;
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, spread);
        CHECK(d.eligible);
        CHECK(!d.clamp);
        CHECK(d.newMoney == money);
        CHECK(d.removedCopper == 0);
    }
    rich.money = upper45 + 1;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, spread);
        CHECK(d.eligible && d.clamp);
        CHECK(d.newMoney == d.upperBoundCopper);
        CHECK(d.removedCopper == 1);
    }

    // A non-pool character, a claimed, hired or owned bot, and a system account are never touched, however rich.
    struct Excluded
    {
        char const* name;
        void (*break_it)(PoolPurseFixFacts&);
    };
    Excluded const excluded[] = {
        { "player character", [](PoolPurseFixFacts& f) { f.poolCharacter = false; } },
        { "claimed", [](PoolPurseFixFacts& f) { f.claimed = true; } },
        { "hired", [](PoolPurseFixFacts& f) { f.hired = true; } },
        { "owned", [](PoolPurseFixFacts& f) { f.owned = true; } },
        { "system account", [](PoolPurseFixFacts& f) { f.systemAccount = true; } },
    };
    for (Excluded const& c : excluded)
    {
        PoolPurseFixFacts f = rich;
        c.break_it(f);
        PoolPurseFixDecision d = DecidePoolPurseFix(f, curve, spread);
        CHECK(!d.eligible);
        CHECK(!d.clamp);
        CHECK(d.newMoney == f.money);
        CHECK(d.removedCopper == 0);
    }

    // The bound uses the configured curve and spread: level 10 (2g) with 0% spread is exactly 2g, with 100% is 4g.
    rich.poolCharacter = true;
    rich.level = 10;
    rich.money = 2ULL * 10000ULL;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, 0);
        CHECK(d.eligible && !d.clamp && d.newMoney == 20000);
    }
    rich.money = 20001;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, 0);
        CHECK(d.clamp && d.newMoney == 20000 && d.removedCopper == 1);
    }
    rich.money = 40000;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, 100);
        CHECK(d.eligible && !d.clamp && d.newMoney == 40000);
    }
    rich.money = 40001;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, curve, 100);
        CHECK(d.clamp && d.newMoney == 40000 && d.removedCopper == 1);
    }

    // A custom parsed curve is honoured (level 5 interpolated in copper from 1g to 20g, spread 0).
    std::vector<StartingPursePoint> custom;
    CHECK(ParseStartingPurseCurve("1:1,10:20", custom));
    rich.level = 5;
    rich.money = 1000000;
    {
        PoolPurseFixDecision d = DecidePoolPurseFix(rich, custom, 0);
        CHECK(d.clamp);
        CHECK(d.upperBoundCopper == 10000ULL + (190000ULL * 4ULL + 4ULL) / 9ULL);
    }

    std::printf("PASS: test_pool_purse_fix_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
