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
// - OrderWakesBot: a movement order of the player (follow, come, stay, hold,
//   move-direct, free) ends whatever downtime the bot sleeps on; one that moves
//   the bot (OrderStandsBot) also stands it up, ending a meal: the player's
//   word wins over a drink. Stay and hold keep a seated meal going.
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
        return verb == "follow" || verb == "come" || verb == "stay" || verb == "hold" ||
            verb == "move-direct" || verb == "free";
    }

    inline bool OrderStandsBot(std::string const& verb)
    {
        return verb == "follow" || verb == "come" || verb == "move-direct";
    }
}
