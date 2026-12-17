#pragma once

// Pure rules for the AI sleep a meal starts, and for orders that end any sleep.
//
// A food or drink item use (UseAction, ItemCastDurationMs: 24 s) and the
// cheat meals (DrinkAction / EatAction: up to 30 s) put the bot's AI to sleep
// for the length of the meal. Every wake-up in PlayerbotAI::UpdateAI (combat
// near, master walking off, bars full) tests "seated on a meal aura" first, so
// a meal whose cast was accepted but never landed left the bot standing still
// and deaf for the whole sleep: the player's follow and come were acknowledged
// and did nothing until the sleep ran out.
//
// Two rules:
// - MealSleepBroken: a meal sleep whose bot is not seated on a meal aura once
//   the grace has passed ends at once (the meal did not start or already
//   ended: stood up, interrupted).
// - Player orders win: any order of the player (addon, `.bot`, `.tb order`,
//   a whispered command) ends whatever the bot sleeps on, so it acts now and
//   goes back to its own behaviour afterwards. An order that makes the bot do
//   something (OrderStandsBot) also stands a seated bot up, ending its meal;
//   the calm ones (stay, hold, rest, drink, eat, free, strategy edits) let a
//   meal go on.
//
// No core includes; tested in tools/test_meal_sleep_policy.cpp.

#include <cstdint>
#include <string>

namespace ai
{
    // Time for a meal cast to land and seat the bot (the deferred spell event
    // runs within the next world update; two seconds leaves room for a slow tick).
    constexpr uint32_t kMealSleepGraceMs = 2000;

    // sinceMs: when the meal sleep began (0 = no meal sleep). untilMs: when it
    // ends on its own. Unsigned arithmetic keeps a wrapping timer correct.
    inline bool MealSleepBroken(uint32_t sinceMs, uint32_t untilMs, uint32_t nowMs, bool seatedOnMeal)
    {
        if (sinceMs == 0 || seatedOnMeal)
            return false;
        uint32_t const elapsed = nowMs - sinceMs;
        uint32_t const span = untilMs - sinceMs;
        return elapsed >= kMealSleepGraceMs && elapsed < span;
    }

    // The meal sleep is over (ran out on its own): forget it.
    inline bool MealSleepOver(uint32_t sinceMs, uint32_t untilMs, uint32_t nowMs)
    {
        return sinceMs != 0 && (nowMs - sinceMs) >= (untilMs - sinceMs);
    }

    inline bool OrderWakesBot(std::string const& verb)
    {
        return !verb.empty();
    }

    inline bool OrderStandsBot(std::string const& verb)
    {
        static char const* const calm[] = { "stay", "hold", "rest", "drink", "eat", "free", "co", "nc", "strategy",
            "formation", "loot", "who", "stats", "status", "roster", "list", "help" };
        if (verb.empty())
            return false;
        for (char const* c : calm)
            if (verb == c)
                return false;
        return true;
    }
}
