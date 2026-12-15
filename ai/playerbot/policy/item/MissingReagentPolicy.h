#pragma once

// What a stocked-out cast is missing, how its one-line tell reads, and how often
// the bots may repeat that line. The AI side gathers the spell's reagent list and
// the bag counts; this header decides and renders them, so the standalone test
// checks the answers without a server.

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <map>
#include <mutex>
#include <string>

namespace TortoiseBots
{
namespace MissingReagent
{

struct ReagentNeed
{
    std::uint32_t itemId = 0;
    std::uint32_t need = 0;
    std::uint32_t held = 0;
};

// The first reagent the bags cannot pay for, or itemId 0 when all are covered.
inline ReagentNeed FirstMissing(ReagentNeed const* needs, std::size_t count)
{
    for (std::size_t i = 0; i < count; ++i)
        if (needs[i].itemId && needs[i].held < needs[i].need)
            return needs[i];
    return ReagentNeed();
}

inline bool IsMissing(ReagentNeed const& missing)
{
    return missing.itemId != 0;
}

// "Arcane Powder x1 (have 0)": the parenthetical only when a count is named.
inline std::string DescribeNeed(ReagentNeed const& missing, char const* name)
{
    std::string text = name && *name ? name : "reagent";
    if (missing.need)
        text += " x" + std::to_string(missing.need) + " (have " + std::to_string(missing.held) + ")";
    return text;
}

// A buff the bots cannot pay for is retried every tick, so its line is spoken once per
// bot, spell and reagent, and the same reagent again only after ten minutes. A line
// past that window is dropped on the next ask, so a bot that logs out leaves nothing
// behind.
class TellThrottle
{
public:
    static constexpr std::time_t REPEAT_SECONDS = 600;

    bool Due(std::uint64_t bot, std::uint32_t spellId, std::uint32_t reagent, std::time_t now)
    {
        std::lock_guard<std::mutex> guard(_lock);
        DropExpired(now);
        Key const key{ bot, spellId, reagent };
        if (_told.find(key) != _told.end())
            return false;
        _told[key] = now;
        return true;
    }

    // The lines remembered right now; the test proves an expired one is gone.
    std::size_t Size()
    {
        std::lock_guard<std::mutex> guard(_lock);
        return _told.size();
    }

private:
    struct Key
    {
        std::uint64_t bot = 0;
        std::uint32_t spellId = 0;
        std::uint32_t reagent = 0;

        bool operator<(Key const& other) const
        {
            if (bot != other.bot)
                return bot < other.bot;
            if (spellId != other.spellId)
                return spellId < other.spellId;
            return reagent < other.reagent;
        }
    };

    void DropExpired(std::time_t now)
    {
        for (auto it = _told.begin(); it != _told.end();)
        {
            if (now - it->second >= REPEAT_SECONDS)
                it = _told.erase(it);
            else
                ++it;
        }
    }

    std::mutex _lock;
    std::map<Key, std::time_t> _told;
};

// One throttle for every tell site, so a spell and the buff it also serves cannot
// each keep their own history for the same bot.
inline TellThrottle& SharedTellThrottle()
{
    static TellThrottle throttle;
    return throttle;
}

} // namespace MissingReagent
} // namespace TortoiseBots
