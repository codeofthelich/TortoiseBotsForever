#pragma once

// When the dashboard sender reports a character's saved look (BOT_APPEARANCE).
// The 2 s roster has no room for every choice, so a character is sent when its
// look is first seen, when it changes, and once in a while after that: a UDP
// datagram can be lost, and a dashboard started after the login has no other
// way to ask. Kept core-free so the rule is testable without a server.

#include <cstdint>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace dashboard_appearance
{
// One saved customization: the option and the chosen value.
using Choice = std::pair<std::uint32_t, std::uint32_t>;

// An unchanged look is repeated after this long (5 min), which also repairs the
// one datagram a character's first appearance may lose.
constexpr std::uint32_t RefreshMs = 300000;

// Whether two choice lists are the same saved look, in the order the player
// object holds them.
inline bool SameChoices(std::vector<Choice> const& a, std::vector<Choice> const& b)
{
    return a == b;
}

// Whether a character must be reported now. nowMs and sentMs are the same
// millisecond clock; sentMs == 0 means never reported.
inline bool Due(bool changed, std::uint32_t nowMs, std::uint32_t sentMs)
{
    if (changed)
        return true;
    return sentMs == 0 || nowMs - sentMs >= RefreshMs;
}
}
}
