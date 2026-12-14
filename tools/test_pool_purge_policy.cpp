// Standalone regression test for `.tb pool purge`'s decisions. Exercises the pure rules without a database or a
// running core:
//   - `purge` is the preview, `purge confirm` the only deleting word, anything else is refused;
//   - a fact that was not answered blocks the whole purge (registry, accounts, characters, auctions, guild gold,
//     guild membership, the pause latch), and so does anything that belongs to somebody else (a guild claim, an
//     auction listing, guild gold, a human session, a guild member outside the pool);
//   - an empty pool is clear: a purge of nothing is still allowed, and still leaves the pool paused;
//   - the persisted pause latch: paused or unreadable blocks the startup reset/refill/auto-start, a missing column
//     (an installation that never applied the migration) does not.
//
// Build and run:
//   g++ -std=c++17 -O1 -Wall -Wextra -I. tools/test_pool_purge_policy.cpp -o /tmp/test_pool_purge_policy
//   /tmp/test_pool_purge_policy

#include "ai/playerbot/policy/world/PoolPurgePolicy.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace TortoiseBots::world;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

namespace
{

PoolPurgeFacts ClearFacts()
{
    PoolPurgeFacts facts;
    facts.poolEnabled = true;
    facts.registryAnswered = true;
    facts.accountsAnswered = true;
    facts.charactersAnswered = true;
    facts.auctionsAnswered = true;
    facts.debtsAnswered = true;
    facts.guildsAnswered = true;
    facts.pauseWritable = true;
    facts.targets = 20;
    return facts;
}

void TestCommandWords()
{
    CHECK(ParsePoolPurgeCommand({}) == PoolPurgeCommand::Preview);
    CHECK(ParsePoolPurgeCommand({ "confirm" }) == PoolPurgeCommand::Confirm);
    CHECK(ParsePoolPurgeCommand({ "CONFIRM" }) == PoolPurgeCommand::Confirm);
    CHECK(ParsePoolPurgeCommand({ " Confirm " }) == PoolPurgeCommand::Invalid);   // the handler trims words; the policy does not guess
    CHECK(ParsePoolPurgeCommand({ "confirm", "now" }) == PoolPurgeCommand::Invalid);
    CHECK(ParsePoolPurgeCommand({ "yes" }) == PoolPurgeCommand::Invalid);
    CHECK(ParsePoolPurgeCommand({ "purge" }) == PoolPurgeCommand::Invalid);
}

void TestClearPool()
{
    char const* reason = "untouched";
    CHECK(DecidePoolPurge(ClearFacts(), &reason) == PoolPurgeVerdict::Clear);
    CHECK(reason == nullptr);

    // An empty pool is clear too: retiring an already empty pool still stores the pause.
    PoolPurgeFacts empty = ClearFacts();
    empty.targets = 0;
    CHECK(DecidePoolPurge(empty) == PoolPurgeVerdict::Clear);
}

void TestEachBlocker()
{
    struct Case
    {
        char const* name;
        void (*break_it)(PoolPurgeFacts&);
    };
    Case const cases[] = {
        { "pool off", [](PoolPurgeFacts& f) { f.poolEnabled = false; } },
        { "reset running", [](PoolPurgeFacts& f) { f.resetRunning = true; } },
        { "creation running", [](PoolPurgeFacts& f) { f.createRunning = true; } },
        { "registry unanswered", [](PoolPurgeFacts& f) { f.registryAnswered = false; } },
        { "accounts unanswered", [](PoolPurgeFacts& f) { f.accountsAnswered = false; } },
        { "characters unanswered", [](PoolPurgeFacts& f) { f.charactersAnswered = false; } },
        { "ownership unproven", [](PoolPurgeFacts& f) { f.unprovenOwnership = true; } },
        { "human session", [](PoolPurgeFacts& f) { f.humanSession = true; } },
        { "guild claim", [](PoolPurgeFacts& f) { f.claimed = 1; } },
        { "auctions unanswered", [](PoolPurgeFacts& f) { f.auctionsAnswered = false; } },
        { "auction owned", [](PoolPurgeFacts& f) { f.auctions = 2; } },
        { "debts unanswered", [](PoolPurgeFacts& f) { f.debtsAnswered = false; } },
        { "guild gold held", [](PoolPurgeFacts& f) { f.guildDebts = 1; } },
        { "guilds unanswered", [](PoolPurgeFacts& f) { f.guildsAnswered = false; } },
        { "guild outsider", [](PoolPurgeFacts& f) { f.guildOutsider = true; } },
        { "pause not writable", [](PoolPurgeFacts& f) { f.pauseWritable = false; } },
    };
    for (Case const& c : cases)
    {
        PoolPurgeFacts facts = ClearFacts();
        c.break_it(facts);
        char const* reason = nullptr;
        if (DecidePoolPurge(facts, &reason) != PoolPurgeVerdict::Blocked || !reason || !*reason)
        {
            std::fprintf(stderr, "FAIL: '%s' did not block the purge\n", c.name);
            std::exit(1);
        }
        ++checks;
        // Blocking one class never clears another: a second broken fact keeps the purge blocked.
        PoolPurgeFacts both = facts;
        both.claimed = 3;
        both.auctions = 1;
        CHECK(DecidePoolPurge(both) == PoolPurgeVerdict::Blocked);
    }
}

void TestOrderAndOneBlockStopsEverything()
{
    // The most fundamental fact names the reason even when every class is broken at once.
    PoolPurgeFacts facts = ClearFacts();
    facts.poolEnabled = false;
    facts.claimed = 4;
    facts.auctions = 9;
    char const* reason = nullptr;
    CHECK(DecidePoolPurge(facts, &reason) == PoolPurgeVerdict::Blocked);
    CHECK(std::string(reason).find("pool is off") != std::string::npos);

    facts = ClearFacts();
    facts.claimed = 1;
    facts.guildDebts = 7;
    reason = nullptr;
    CHECK(DecidePoolPurge(facts, &reason) == PoolPurgeVerdict::Blocked);
    CHECK(std::string(reason).find("guild-claimed") != std::string::npos);
}

void TestPauseLatch()
{
    // A readable, clear latch allows the startup reset/refill/auto-start.
    CHECK(PoolPauseLatchFromRead(false, true, false) == PoolPauseLatch::Clear);
    CHECK(!PoolPurgeBlocksStart(PoolPauseLatch::Clear));

    // A purge stored its pause: nothing starts until `.tb pool start` clears it.
    CHECK(PoolPauseLatchFromRead(false, true, true) == PoolPauseLatch::Paused);
    CHECK(PoolPurgeBlocksStart(PoolPauseLatch::Paused));

    // A read that did not answer fails closed.
    CHECK(PoolPauseLatchFromRead(false, false, false) == PoolPauseLatch::Unreadable);
    CHECK(PoolPurgeBlocksStart(PoolPauseLatch::Unreadable));

    // The column is missing (the pause migration was never applied): no purge could have stored a pause.
    CHECK(PoolPauseLatchFromRead(true, false, false) == PoolPauseLatch::Clear);
    CHECK(!PoolPurgeBlocksStart(PoolPauseLatch::Clear));
}

void TestCappedLines()
{
    // A reply under the cap is unchanged, including one exactly at it.
    std::vector<std::string> few;
    for (int i = 0; i < 20; ++i)
        few.push_back("line " + std::to_string(i));
    std::vector<std::string> const same = CappedPoolPurgeLines(few);
    CHECK(same.size() == 20);
    CHECK(same.back() == "line 19");

    // A broken read on a big pool is cut to the first 20 lines plus one count: a thousand failures cannot flood the chat.
    std::vector<std::string> many;
    for (int i = 0; i < 1000; ++i)
        many.push_back("target " + std::to_string(i) + " could not be read");
    std::vector<std::string> const capped = CappedPoolPurgeLines(many);
    CHECK(capped.size() == 21);
    CHECK(capped.front() == "target 0 could not be read");
    CHECK(capped[19] == "target 19 could not be read");
    CHECK(capped.back() == "... and 980 more line(s)");

    // One past the cap is still one count, never a dropped line without a word about it.
    std::vector<std::string> const just = CappedPoolPurgeLines(std::vector<std::string>(21, "x"));
    CHECK(just.size() == 21);
    CHECK(just.back() == "... and 1 more line(s)");
}

} // namespace

int main()
{
    TestCommandWords();
    TestClearPool();
    TestEachBlocker();
    TestOrderAndOneBlockStopsEverything();
    TestPauseLatch();
    TestCappedLines();
    std::printf("OK: %d checks\n", checks);
    return 0;
}
