// #902 combat arena: the pure half of `.tb arena` (host/cmd/TbArena.cpp). When a fight is over, what it is called, the command words and
// the strings the result line carries. No core header; tested by forever/tools/test_arena_pure.cpp
// (g++ -std=c++17 -I. forever/tools/test_arena_pure.cpp).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace arena
{
enum class Outcome { Running, Won, Died, Broke, Timeout, Gone };

inline char const* OutcomeName(Outcome o)
{
    switch (o)
    {
        case Outcome::Won: return "won";
        case Outcome::Died: return "died";
        case Outcome::Broke: return "broke";
        case Outcome::Timeout: return "timeout";
        case Outcome::Gone: return "gone";
        default: return "running";
    }
}

constexpr std::uint32_t kTimeoutMs = 120000;
// No living spawn has fought the bot for this long: the bot ran away or the spawns gave up (evade).
constexpr std::uint32_t kBrokeMs = 10000;
// The bot is given this long to reach its slot on GM Island before the fight is abandoned.
constexpr std::uint32_t kTravelTimeoutMs = 30000;
// Between landing on the slot and the spawns: the client's own map load settles.
constexpr std::uint32_t kReadyMs = 1000;
constexpr int kMinCount = 1;
constexpr int kMaxCount = 5;
// The fight slots: a square grid on GM Island, only the points inside the radius.
constexpr float kSlotStepYd = 50.0f;
constexpr float kSlotRadiusYd = 200.0f;

// One update of a running fight. mobsAlive counts the spawns still alive; noContactMs is how long no living spawn has had the bot
// as its victim or been the bot's victim. A bot that left the world is handled by the caller (`Gone`).
inline Outcome Judge(bool botDead, int mobsAlive, std::uint32_t elapsedMs, std::uint32_t noContactMs)
{
    if (botDead)
        return Outcome::Died;
    if (mobsAlive <= 0)
        return Outcome::Won;
    if (elapsedMs >= kTimeoutMs)
        return Outcome::Timeout;
    if (noContactMs >= kBrokeMs)
        return Outcome::Broke;
    return Outcome::Running;
}

// One spawn's side of the contact test. Either unit naming the other is a fight; so is the bot's living pet, in
// either direction. A hunter that switches to ranged calls AttackStop, which clears its victim and selection, so a
// pet-tanked fight has no contact of the hunter's own while it shoots: counting the pet keeps that a fight.
struct ContactState
{
    bool botVictimIsSpawn = false;
    bool spawnVictimIsBot = false;
    bool petAlive = false;
    bool petVictimIsSpawn = false;
    bool spawnVictimIsPet = false;
};

inline bool IsFightContact(ContactState const& state)
{
    return state.botVictimIsSpawn || state.spawnVictimIsBot ||
        (state.petAlive && (state.petVictimIsSpawn || state.spawnVictimIsPet));
}

inline bool ParseU32(std::string_view text, std::uint32_t& out)
{
    if (text.empty() || text.size() > 10)
        return false;
    std::uint64_t value = 0;
    for (char c : text)
    {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + std::uint64_t(c - '0');
        if (value > 0xFFFFFFFFull)
            return false;
    }
    out = std::uint32_t(value);
    return true;
}

struct Args
{
    std::string bot;
    std::uint32_t entry = 0;
    int count = 1;
    std::uint32_t level = 0;    // 0 = the creature's own level (dummy defaults to 63)
    bool dummy = false;
    std::uint32_t seconds = 60;
    bool fightBack = false;
    bool ok = false;
    char const* error = "";
};

inline bool EqualsIgnoreCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z')
            ca = char(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = char(cb - 'A' + 'a');
        if (ca != cb)
            return false;
    }
    return true;
}

// `.tb arena <bot> <creature entry> [count 1-5] [level=<n>]` or `.tb arena <bot> dummy [seconds=60] [level=63] [fightback=0|1]`.
inline Args ParseArgs(std::vector<std::string> const& words)
{
    Args args;
    if (words.size() < 2)
    {
        args.error = "usage";
        return args;
    }
    args.bot = words[0];
    if (args.bot.empty())
    {
        args.error = "usage";
        return args;
    }
    if (EqualsIgnoreCase(words[1], "dummy"))
    {
        if (words.size() > 5)
        {
            args.error = "usage";
            return args;
        }
        args.dummy = true;
        args.count = 1;
        args.level = 63;
        args.seconds = 60;
        args.fightBack = false;
        bool secondsSeen = false, levelSeen = false, fightBackSeen = false;
        for (std::size_t i = 2; i < words.size(); ++i)
        {
            std::string const& word = words[i];
            if (word.compare(0, 8, "seconds=") == 0)
            {
                std::uint32_t sec = 0;
                if (secondsSeen || !ParseU32(std::string_view(word).substr(8), sec) || sec < 10 || sec > 600)
                {
                    args.error = "usage";
                    return args;
                }
                args.seconds = sec;
                secondsSeen = true;
            }
            else if (word.compare(0, 6, "level=") == 0)
            {
                std::uint32_t level = 0;
                if (levelSeen || !ParseU32(std::string_view(word).substr(6), level) || level < 1 || level > 255)
                {
                    args.error = "usage";
                    return args;
                }
                args.level = level;
                levelSeen = true;
            }
            else if (word.compare(0, 10, "fightback=") == 0)
            {
                std::uint32_t fb = 0;
                if (fightBackSeen || !ParseU32(std::string_view(word).substr(10), fb) || fb > 1)
                {
                    args.error = "usage";
                    return args;
                }
                args.fightBack = fb != 0;
                fightBackSeen = true;
            }
            else
            {
                args.error = "usage";
                return args;
            }
        }
        args.ok = true;
        return args;
    }

    if (words.size() > 4 || !ParseU32(words[1], args.entry) || args.entry == 0)
    {
        args.error = "usage";
        return args;
    }
    bool countSeen = false, levelSeen = false;
    for (std::size_t i = 2; i < words.size(); ++i)
    {
        std::string const& word = words[i];
        if (word.compare(0, 6, "level=") == 0)
        {
            std::uint32_t level = 0;
            if (levelSeen || !ParseU32(std::string_view(word).substr(6), level) || level < 1 || level > 255)
            {
                args.error = "usage";
                args.ok = false;
                return args;
            }
            args.level = level;
            levelSeen = true;
        }
        else
        {
            std::uint32_t count = 0;
            if (countSeen || !ParseU32(word, count) || count < std::uint32_t(kMinCount) || count > std::uint32_t(kMaxCount))
            {
                args.error = "usage";
                args.ok = false;
                return args;
            }
            args.count = int(count);
            countSeen = true;
        }
    }
    args.ok = true;
    return args;
}

inline std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

// The engine prints the combat strategies as "a, b, c" (or "(none)"): the result line wants them as "a,b,c" with spaces replaced by '_'.
inline std::string KitText(std::string_view combatStrategies)
{
    std::string out;
    std::size_t pos = 0;
    while (pos <= combatStrategies.size())
    {
        std::size_t const comma = combatStrategies.find(',', pos);
        std::string_view name = Trim(combatStrategies.substr(pos, comma == std::string_view::npos ? std::string_view::npos : comma - pos));
        if (!name.empty() && name != "(none)")
        {
            if (!out.empty())
                out += ',';
            for (char c : name)
                out += c == ' ' ? '_' : c;
        }
        if (comma == std::string_view::npos)
            break;
        pos = comma + 1;
    }
    return out;
}

inline std::string NameWithUnderscores(std::string_view name)
{
    std::string out(name);
    for (char& c : out)
        if (c == ' ')
            c = '_';
    return out;
}

inline std::string CastsText(std::map<std::uint32_t, std::uint32_t> const& casts)
{
    std::string out;
    for (auto const& [spellId, count] : casts)
    {
        if (!out.empty())
            out += ';';
        out += std::to_string(spellId);
        out += ':';
        out += std::to_string(count);
    }
    return out;
}

inline std::uint32_t HealthPct(std::uint32_t health, std::uint32_t maxHealth)
{
    if (maxHealth == 0)
        return 0;
    if (health > maxHealth)
        health = maxHealth;
    return health * 100 / maxHealth;
}

struct Spot
{
    float x = 0.0f;
    float y = 0.0f;
};

// The GM Island grid: points at stepYd spacing on both axes, centred on (centerX, centerY), inside radiusYd of the centre.
inline std::vector<Spot> GridSpots(float centerX, float centerY, float stepYd = kSlotStepYd, float radiusYd = kSlotRadiusYd)
{
    std::vector<Spot> spots;
    if (stepYd <= 0.0f || radiusYd < 0.0f)
        return spots;
    int const steps = int(radiusYd / stepYd + 0.5f);
    for (int ix = -steps; ix <= steps; ++ix)
        for (int iy = -steps; iy <= steps; ++iy)
        {
            float const dx = float(ix) * stepYd;
            float const dy = float(iy) * stepYd;
            if (dx * dx + dy * dy <= radiusYd * radiusYd)
                spots.push_back(Spot{ centerX + dx, centerY + dy });
        }
    return spots;
}
} // namespace arena
} // namespace TortoiseBots
