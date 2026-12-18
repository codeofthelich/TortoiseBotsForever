#pragma once

// The decisions behind `.tb pool purse fix [dry]`: clamping a pool bot's carried gold to the starting-purse
// curve's upper bound for its level. Header-only and free of core/database types, like the other pool policies;
// host/pool/TbPoolPurse.cpp gathers the facts and changes the purses, and
// forever/tools/test_pool_purse_fix_policy.cpp exercises these rules.

#include "runtime/PoolSpawnPolicy.h"

#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace world
{

// The words after `purse`: `fix` applies, `fix dry` previews; anything else is refused.
enum class PoolPurseCommand : std::uint8_t
{
    Invalid,
    Fix,
    FixDry,
};

inline std::string LowerPoolPurseWord(std::string const& word)
{
    std::string lowered = word;
    for (char& c : lowered)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lowered;
}

inline PoolPurseCommand ParsePoolPurseCommand(std::vector<std::string> const& words)
{
    if (words.empty() || LowerPoolPurseWord(words[0]) != "fix")
        return PoolPurseCommand::Invalid;
    if (words.size() == 1)
        return PoolPurseCommand::Fix;
    if (words.size() == 2 && LowerPoolPurseWord(words[1]) == "dry")
        return PoolPurseCommand::FixDry;
    return PoolPurseCommand::Invalid;
}

// What the host knows about one ready pool character. `poolCharacter` is the pool registry's ready row on a trusted
// pool account; the others are the people or services whose purse is never touched.
struct PoolPurseFixFacts
{
    bool poolCharacter = false;
    bool claimed = false;        // guild-claimed bot
    bool hired = false;          // hired companion (or on a hire account)
    bool owned = false;          // owned alt, or a pool bot bound to a master
    bool systemAccount = false;  // auction-house seller/buyer or another system account
    std::uint32_t level = 1;
    std::uint64_t money = 0;
};

struct PoolPurseFixDecision
{
    bool eligible = false;
    bool clamp = false;
    std::uint64_t upperBoundCopper = 0;
    std::uint64_t newMoney = 0;
    std::uint64_t removedCopper = 0;
};

// A pool bot above the curve's upper bound is clamped to it; one at or below keeps its purse. Every bot that is not a
// plain pool bot is left untouched.
inline PoolPurseFixDecision DecidePoolPurseFix(PoolPurseFixFacts const& facts,
    std::vector<StartingPursePoint> const& curve, std::uint32_t spreadPercent)
{
    PoolPurseFixDecision out;
    out.newMoney = facts.money;
    out.eligible = facts.poolCharacter && !facts.claimed && !facts.hired && !facts.owned && !facts.systemAccount;
    if (!out.eligible)
        return out;
    out.upperBoundCopper = StartingPurseBounds(curve, facts.level, spreadPercent).maxCopper;
    if (facts.money > out.upperBoundCopper)
    {
        out.clamp = true;
        out.newMoney = out.upperBoundCopper;
        out.removedCopper = facts.money - out.upperBoundCopper;
    }
    return out;
}

} // namespace world
} // namespace TortoiseBots
