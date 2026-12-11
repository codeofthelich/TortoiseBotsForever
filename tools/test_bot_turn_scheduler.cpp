// Standalone regression test for the random-pool turn scheduler
// (runtime/BotTurnScheduler.h). Exercises the rules that must not regress:
// a turn is due at the AI's own delay but never later than the situation
// allows, AI combat counts as combat, the due check survives the world
// clock wrapping, due bots are served most overdue relative to their
// tolerance, and in a simulated overloaded pool no bot starves while fights
// stay ahead of idle walking.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_bot_turn_scheduler.cpp -o /tmp/test_bot_turn_scheduler
//   /tmp/test_bot_turn_scheduler

#include "../runtime/BotTurnScheduler.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

using namespace TortoiseBots;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestNextDueCapsTheAiDelay()
{
    // The AI's own delay wins while it is shorter than the situation's cap.
    CHECK(TurnNextDueMs(1000, 100, TurnSituation::Combat) == 1100);
    CHECK(TurnNextDueMs(1000, 1000, TurnSituation::Normal) == 2000);
    CHECK(TurnNextDueMs(1000, 0, TurnSituation::Normal) == 1000);
    // A long wait (GCD, cast, passive delay) is cut to the cap, so reactions
    // still run in a fight and an idle bot still looks around.
    CHECK(TurnNextDueMs(1000, 1500, TurnSituation::Combat) == 1400);
    CHECK(TurnNextDueMs(1000, 10000, TurnSituation::Normal) == 4000);
    CHECK(TurnNextDueMs(1000, 5000, TurnSituation::Dead) == 2000);
    CHECK(TurnNextDueMs(1000, 5000, TurnSituation::Battleground) == 2000);
    CHECK(TurnNextDueMs(1000, 2000, TurnSituation::Teleport) == 1100);
    // More urgent situations never tolerate a longer wait.
    CHECK(TurnMaxWaitMs(TurnSituation::Teleport) <= TurnMaxWaitMs(TurnSituation::Combat));
    CHECK(TurnMaxWaitMs(TurnSituation::Combat) <= TurnMaxWaitMs(TurnSituation::Dead));
    CHECK(TurnMaxWaitMs(TurnSituation::Dead) <= TurnMaxWaitMs(TurnSituation::Normal));
    CHECK(TurnMaxWaitMs(TurnSituation::Battleground) <= TurnMaxWaitMs(TurnSituation::Normal));
}

static void TestAiCombatCountsAsCombat()
{
    TurnFacts facts;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Normal);
    // The core's flag alone, the AI's combat engine alone (closing on or
    // pulling a target, a moment after the core drops it), or both: combat.
    facts.coreCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.coreCombat = false;
    facts.aiCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.coreCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    // AI combat inside a battleground is still the faster combat class.
    facts.coreCombat = false;
    facts.battleground = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.aiCombat = false;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Battleground);
    // Teleport and death outrank a stale AI combat state.
    facts.aiCombat = true;
    facts.alive = false;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Dead);
    facts.teleporting = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Teleport);
}

static void TestDueSurvivesClockWrap()
{
    CHECK(TurnIsDue(500, 500));
    CHECK(TurnIsDue(501, 500));
    CHECK(!TurnIsDue(499, 500));
    // Due just before the wrap, checked just after it.
    uint32_t const dueMs = 0xFFFFFF00u;
    CHECK(TurnIsDue(0x00000010u, dueMs));
    // Due just after the wrap, checked just before it.
    CHECK(!TurnIsDue(0xFFFFFF00u, TurnNextDueMs(0xFFFFFF00u, 1000, TurnSituation::Normal)));
}

static void TestOrderIsRelativeToTolerance()
{
    uint32_t const now = 10000;
    std::vector<DueTurn> due = {
        {1, now - 1000, TurnSituation::Normal}, // 1000 of 3000 = 0.33
        {2, now - 200, TurnSituation::Combat},  // 200 of 400 = 0.50
        {3, now - 2000, TurnSituation::Normal}, // 2000 of 3000 = 0.67
        {4, now - 100, TurnSituation::Combat},  // 100 of 400 = 0.25
        {5, now, TurnSituation::Normal},        // just due
        {6, now, TurnSituation::Combat},        // just due, more urgent
    };
    OrderDueTurns(due, now);
    std::vector<uint32_t> order;
    for (DueTurn const& t : due)
        order.push_back(t.guidLow);
    CHECK((order == std::vector<uint32_t>{3, 2, 1, 4, 6, 5}));

    // Ordering also holds across the clock wrap.
    uint32_t const wrapNow = 0x00000100u;
    std::vector<DueTurn> wrapped = {
        {7, wrapNow - 50, TurnSituation::Normal},
        {8, wrapNow - 0x200, TurnSituation::Normal}, // due before the wrap
    };
    OrderDueTurns(wrapped, wrapNow);
    CHECK(wrapped[0].guidLow == 8);
}

static void TestNearPlayerRunsFirstWithoutStarving()
{
    // Near beats far even when the far bot is later: a just-due near bot
    // runs before a 2 s-late walker. Inside each group today's order
    // holds (most overdue relative to tolerance, then situation, guid).
    uint32_t const now = 50000;
    std::vector<DueTurn> due = {
        {1, now - 2000, TurnSituation::Normal, false}, // 2000/3000 = 0.67
        {2, now - 100, TurnSituation::Combat, false},  // 100/400 = 0.25
        {3, now, TurnSituation::Normal, true},          // just due
        {4, now - 150, TurnSituation::Combat, true},    // 150/400 = 0.375
    };
    OrderDueTurns(due, now);
    CHECK(due[0].nearPlayer);
    CHECK(due[1].nearPlayer);
    CHECK(!due[2].nearPlayer);
    CHECK(!due[3].nearPlayer);
    CHECK(due[0].guidLow == 4);
    CHECK(due[1].guidLow == 3);
    CHECK(due[2].guidLow == 1);
    CHECK(due[3].guidLow == 2);
}

static void TestArrivalMakesDueAtOnce()
{
    // Only the walk-to-WORK edge wakes the bot: failed moves (still en
    // route), drops (nulled to NONE), expiry without work, cooldowns and
    // re-picks never do, so an unreachable target cannot tighten its loop.
    CHECK(TravelArrivalMakesDueAtOnce(true, true));
    CHECK(!TravelArrivalMakesDueAtOnce(true, false));
    CHECK(!TravelArrivalMakesDueAtOnce(false, true));
    CHECK(!TravelArrivalMakesDueAtOnce(false, false));
}

static void TestCompletionMakesDueAtOnce()
{
    // Only WORK-to-EXPIRED on the same target wakes the bot: a drop (NONE),
    // a cooldown, a failure or a re-pick never expires, so none wakes it.
    CHECK(TravelCompletionMakesDueAtOnce(true, true));
    CHECK(!TravelCompletionMakesDueAtOnce(true, false));
    CHECK(!TravelCompletionMakesDueAtOnce(false, true));
    CHECK(!TravelCompletionMakesDueAtOnce(false, false));
}

static void TestReadyIsTheOwnAiDelayAgainstRealElapsed()
{
    // The AI asked for 1600 ms (an instant ability): due at the 400 ms combat
    // cap, it is a poll until the real elapsed since its last turn reaches it.
    CHECK(!TurnIsReady(1600, 0));
    CHECK(!TurnIsReady(1600, 399));
    CHECK(!TurnIsReady(1600, 1599));
    CHECK(TurnIsReady(1600, 1600));
    CHECK(TurnIsReady(1600, 5000));
    // A short action delay in combat is ready at the 100 ms it asked for.
    CHECK(TurnIsReady(100, 100));
    // No brain, or no delay left, is always ready.
    CHECK(TurnIsReady(0, 0));
    CHECK(TurnIsReady(0, 5));
}

static void TestReadyRunsFirstThenNearThenLateness()
{
    uint32_t const now = 20000;
    std::vector<DueTurn> due = {
        {1, now - 2000, TurnSituation::Normal, true, false},   // very late and near, but a poll
        {2, now - 100, TurnSituation::Combat, false, true},    // ready, just due
        {3, now - 300, TurnSituation::Combat, false, true},    // ready, later than 2
        {4, now - 500, TurnSituation::Combat, true, false},    // near poll
    };
    OrderDueTurns(due, now);
    std::vector<uint32_t> order;
    for (DueTurn const& t : due)
        order.push_back(t.guidLow);
    // Ready first (most overdue relative to tolerance: 3 then 2), then the
    // near poll, then the far one.
    CHECK((order == std::vector<uint32_t>{3, 2, 4, 1}));
}

// The pool pass as BotMgr::Update runs it now, on three bots: always-order
// bots run whole every pass, then only ready due bots spend a turn (most
// overdue first), and the due-but-not-ready rest is cheap-polled at its
// situation cadence without touching its turn clock.
struct PassBot
{
    uint32_t guidLow;
    uint32_t aiDelayMs;
    bool alwaysOrder = false;
    uint32_t lastTurnMs;
    uint32_t lastPollMs;
    uint32_t dueMs;
    uint32_t turns = 0;
    uint32_t polls = 0;
};

static PassBot* ByGuid(std::vector<PassBot>& bots, uint32_t guidLow)
{
    for (PassBot& b : bots)
        if (b.guidLow == guidLow)
            return &b;
    std::abort();
}

static void PoolPass(std::vector<PassBot>& bots, uint32_t nowMs, uint32_t diffMs, uint32_t slots)
{
    for (PassBot& b : bots)
        if (b.alwaysOrder)
        {
            b.lastTurnMs = b.lastPollMs = nowMs;
            ++b.turns;
        }

    std::vector<DueTurn> due;
    for (PassBot const& b : bots)
    {
        if (b.alwaysOrder || !TurnIsDue(nowMs, b.dueMs))
            continue;
        DueTurn turn{b.guidLow, b.dueMs, TurnSituation::Combat};
        uint32_t const sinceLast = b.lastTurnMs ? nowMs - b.lastTurnMs : diffMs;
        turn.ready = TurnIsReady(b.aiDelayMs, sinceLast);
        due.push_back(turn);
    }
    OrderDueTurns(due, nowMs);

    uint32_t served = 0;
    size_t i = 0;
    for (; i < due.size() && due[i].ready; ++i)
    {
        if (served == slots)
            break;
        PassBot& b = *ByGuid(bots, due[i].guidLow);
        b.lastTurnMs = b.lastPollMs = nowMs;
        b.dueMs = nowMs + std::min(b.aiDelayMs, TurnMaxWaitMs(TurnSituation::Combat));
        ++b.turns;
        ++served;
    }
    for (; i < due.size(); ++i)
    {
        PassBot& b = *ByGuid(bots, due[i].guidLow);
        uint32_t const sincePoll = b.lastPollMs ? nowMs - b.lastPollMs : diffMs;
        if (sincePoll < TurnMaxWaitMs(TurnSituation::Combat))
            continue;
        b.lastPollMs = nowMs;
        ++b.polls;
    }
}

static void TestPollsSpendNoSlotAndKeepTheirClock()
{
    uint32_t const origin = 30000;
    std::vector<PassBot> bots = {
        {1, 100, false, origin, origin, origin},           // ready now (elapsed 0 < 100? see below)
        {2, 1600, false, origin - 500, origin - 500, origin - 500}, // 1100 ms still to run
        {3, 1600, true, origin - 500, origin, origin},     // always-order, same delay
    };
    bots[0].lastTurnMs = bots[0].lastPollMs = origin - 200; // elapsed 200 >= its 100 ms delay
    bots[0].dueMs = origin;
    bots[1].dueMs = origin;
    bots[1].lastTurnMs = bots[1].lastPollMs = origin - 500;

    // One slot: the ready bot takes it, the not-ready one keeps its clock and
    // the always-order bot runs whole despite its delay. The poll that was
    // already due at its 400 ms cadence runs cheaply, without a turn.
    PoolPass(bots, origin, 50, 1);
    CHECK(bots[0].turns == 1);
    CHECK(bots[1].turns == 0);
    CHECK(bots[1].polls == 1);
    CHECK(bots[1].lastTurnMs == origin - 500);
    CHECK(bots[1].dueMs == origin);
    CHECK(bots[2].turns == 1);

    // The next pass is another poll for it and still no turn.
    uint32_t const pollAt = origin + 400;
    PoolPass(bots, pollAt, 50, 1);
    CHECK(bots[1].turns == 0);
    CHECK(bots[1].polls == 2);
    CHECK(bots[1].lastTurnMs == origin - 500);
    CHECK(bots[2].turns == 2); // always-order: every pass

    // Round the clock: at its own delay the bot is ready and the very next
    // pass serves it, so the gap is the delay, not delay + one turn wait.
    uint32_t const readyAt = origin - 500 + 1600;
    PoolPass(bots, readyAt, 50, 1);
    CHECK(bots[1].turns == 1);
    CHECK(bots[1].lastTurnMs == readyAt);
}


// A pool the way BotManager drives it: each tick collect the due bots, order
// them, serve as many as the budget allows, and set each served bot's next due
// from its AI delay. Every turn costs one budget unit.
struct SimBot
{
    uint32_t guidLow;
    TurnSituation situation;
    uint32_t aiDelayMs;
    uint32_t dueMs = 0;
    uint32_t lastTurnMs = 0;
    uint32_t turns = 0;
    uint32_t maxGapMs = 0;
    uint64_t gapSumMs = 0;
    bool nearPlayer = false;
};

static void Simulate(std::vector<SimBot>& bots, uint32_t turnsPerTick, uint32_t tickMs, uint32_t ticks)
{
    uint32_t now = 1000;
    for (SimBot& b : bots)
        b.dueMs = b.lastTurnMs = now;
    std::map<uint32_t, SimBot*> byGuid;
    for (SimBot& b : bots)
        byGuid[b.guidLow] = &b;

    for (uint32_t t = 0; t < ticks; ++t, now += tickMs)
    {
        std::vector<DueTurn> due;
        for (SimBot const& b : bots)
        {
            if (!TurnIsDue(now, b.dueMs))
                continue;
            DueTurn turn{b.guidLow, b.dueMs, b.situation, b.nearPlayer};
            turn.ready = TurnIsReady(b.aiDelayMs, now - b.lastTurnMs);
            due.push_back(turn);
        }
        OrderDueTurns(due, now);
        uint32_t served = 0;
        for (DueTurn const& d : due)
        {
            if (!d.ready || served++ == turnsPerTick)
                break;
            SimBot& b = *byGuid[d.guidLow];
            uint32_t const gap = now - b.lastTurnMs;
            if (b.turns)
            {
                b.maxGapMs = std::max(b.maxGapMs, gap);
                b.gapSumMs += gap;
            }
            ++b.turns;
            b.lastTurnMs = now;
            b.dueMs = TurnNextDueMs(now, b.aiDelayMs, b.situation);
        }
    }
}

static void TestOverloadedNearPoolStarvesNobody()
{
    // Near bots first under overload, distant bots still turn: 20 near
    // walkers (1 s) against 170 distant ones, room for 10 per 50 ms tick.
    // First sweep serves every near bot before any distant one; after that
    // the distant backlog climbs the order, so nobody starves.
    std::vector<SimBot> bots;
    for (uint32_t i = 0; i < 20; ++i)
    {
        bots.push_back({i + 1, TurnSituation::Normal, 1000});
        bots.back().nearPlayer = true;
    }
    for (uint32_t i = 0; i < 170; ++i)
        bots.push_back({i + 1000, TurnSituation::Normal, 1000});
    uint32_t now = 1000;
    std::map<uint32_t, SimBot*> byGuid;
    for (SimBot& b : bots)
    {
        b.dueMs = b.lastTurnMs = now;
        byGuid[b.guidLow] = &b;
    }
    for (uint32_t t = 0; t < 2000; ++t, now += 50)
    {
        std::vector<DueTurn> due;
        for (SimBot const& b : bots)
            if (TurnIsDue(now, b.dueMs))
                due.push_back({b.guidLow, b.dueMs, b.situation, b.nearPlayer});
        OrderDueTurns(due, now);
        if (t == 0)
        {
            for (uint32_t s = 0; s < 10; ++s)
                CHECK(byGuid[due[s].guidLow]->nearPlayer);
            for (uint32_t s = 10; s < 20; ++s)
                CHECK(byGuid[due[s].guidLow]->nearPlayer);
        }
        uint32_t served = 0;
        for (DueTurn const& d : due)
        {
            if (served++ == 10)
                break;
            SimBot& b = *byGuid[d.guidLow];
            uint32_t const gap = now - b.lastTurnMs;
            if (b.turns)
            {
                b.maxGapMs = std::max(b.maxGapMs, gap);
                b.gapSumMs += gap;
            }
            ++b.turns;
            b.lastTurnMs = now;
            b.dueMs = TurnNextDueMs(now, b.aiDelayMs, b.situation);
        }
    }
    for (SimBot const& b : bots)
        CHECK(b.turns > 10);
    std::printf("  near-first overload: every near bot served in the first two sweeps, nobody starved\n");
}

static void TestUnderloadedPoolRunsOnTime()
{
    // 10 fighting bots (AI asks every 100 ms) and 40 walking ones (1 s):
    // 100 + 40 = 140 turns/s against 20 per 50 ms tick = 400/s of room.
    std::vector<SimBot> bots;
    for (uint32_t i = 0; i < 10; ++i)
        bots.push_back({i + 1, TurnSituation::Combat, 100});
    for (uint32_t i = 0; i < 40; ++i)
        bots.push_back({i + 100, TurnSituation::Normal, 1000});
    Simulate(bots, 20, 50, 400);
    for (SimBot const& b : bots)
    {
        // Served at the AI's own delay plus at most one pass's contention:
        // a just-ready bot can queue behind a batch of overdue walkers by
        // lateness (the turn after it is served at once).
        CHECK(b.maxGapMs <= b.aiDelayMs + 2 * 50);
        CHECK(b.turns > 0);
    }
}

static void TestOverloadedPoolStarvesNobody()
{
    // 20 fighting bots (100 ms), 10 dead (1 s) and 170 walking (1 s):
    // 200 + 10 + 170 = 380 turns/s wanted, room for 10 per 50 ms tick = 200/s.
    std::vector<SimBot> bots;
    for (uint32_t i = 0; i < 20; ++i)
        bots.push_back({i + 1, TurnSituation::Combat, 100});
    for (uint32_t i = 0; i < 10; ++i)
        bots.push_back({i + 100, TurnSituation::Dead, 1000});
    for (uint32_t i = 0; i < 170; ++i)
        bots.push_back({i + 1000, TurnSituation::Normal, 1000});
    Simulate(bots, 10, 50, 2000);

    uint32_t combatMax = 0, deadMax = 0, normalMax = 0;
    uint64_t combatSum = 0, combatTurns = 0, normalSum = 0, normalTurns = 0;
    for (SimBot const& b : bots)
    {
        CHECK(b.turns > 10); // nobody starves
        if (b.situation == TurnSituation::Combat)
        {
            combatMax = std::max(combatMax, b.maxGapMs);
            combatSum += b.gapSumMs;
            combatTurns += b.turns - 1;
        }
        else if (b.situation == TurnSituation::Dead)
            deadMax = std::max(deadMax, b.maxGapMs);
        else
        {
            normalMax = std::max(normalMax, b.maxGapMs);
            normalSum += b.gapSumMs;
            normalTurns += b.turns - 1;
        }
    }
    uint64_t const combatMean = combatSum / combatTurns;
    uint64_t const normalMean = normalSum / normalTurns;
    std::printf("  overload: combat mean %llu ms max %u, dead max %u, normal mean %llu ms max %u\n",
        static_cast<unsigned long long>(combatMean), combatMax, deadMax,
        static_cast<unsigned long long>(normalMean), normalMax);
    // Fights stay far ahead of walking, and every wait stays bounded.
    CHECK(combatMean * 3 < normalMean);
    CHECK(combatMax < 1000);
    CHECK(deadMax < normalMax);
    CHECK(normalMax < 5000);
}

int main()
{
    TestNextDueCapsTheAiDelay();
    TestAiCombatCountsAsCombat();
    TestDueSurvivesClockWrap();
    TestOrderIsRelativeToTolerance();
    TestNearPlayerRunsFirstWithoutStarving();
    TestArrivalMakesDueAtOnce();
    TestCompletionMakesDueAtOnce();
    TestReadyIsTheOwnAiDelayAgainstRealElapsed();
    TestReadyRunsFirstThenNearThenLateness();
    TestPollsSpendNoSlotAndKeepTheirClock();
    TestUnderloadedPoolRunsOnTime();
    TestOverloadedPoolStarvesNobody();
    TestOverloadedNearPoolStarvesNobody();
    return 0;
}
