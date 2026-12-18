#pragma once

// The words after `.tb pool pairs fix`: `fix` applies, `fix dry` previews; anything else is refused. Header-only and
// free of core types, like PoolPurseFixPolicy.h; host/pool/TbPoolReset.cpp gathers the facts and runs the repair.

#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace world
{

enum class PoolPairsCommand : std::uint8_t
{
    Invalid,
    Fix,
    FixDry,
};

inline std::string LowerPoolPairsWord(std::string const& word)
{
    std::string lowered = word;
    for (char& c : lowered)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lowered;
}

inline PoolPairsCommand ParsePoolPairsCommand(std::vector<std::string> const& words)
{
    if (words.empty() || LowerPoolPairsWord(words[0]) != "fix")
        return PoolPairsCommand::Invalid;
    if (words.size() == 1)
        return PoolPairsCommand::Fix;
    if (words.size() == 2 && LowerPoolPairsWord(words[1]) == "dry")
        return PoolPairsCommand::FixDry;
    return PoolPairsCommand::Invalid;
}

} // namespace world
} // namespace TortoiseBots
