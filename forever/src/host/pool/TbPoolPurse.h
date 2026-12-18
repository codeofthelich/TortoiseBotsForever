#pragma once

// `.tb pool purse fix [dry]`: clamp existing pool bots' carried gold to the starting-purse curve's upper bound for
// their level. Only ready pool characters on trusted pool accounts are considered; guild-claimed, hired, owned,
// bound and auction-house system characters are never touched. World thread only.

#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace pool
{

struct PurseFixReport
{
    bool ok = false;
    bool dryRun = true;
    std::uint32_t scanned = 0;
    std::uint32_t clamped = 0;
    std::uint32_t skipped = 0;
    std::uint32_t withinBound = 0;
    std::uint64_t removedCopper = 0;
    std::string message;              // why nothing ran, when `ok` is false
    std::string summary;
    std::vector<std::string> lines;   // one per clamped (or dry-run would-clamp) bot
};

// `dryRun` reports what it would clamp without writing anything.
PurseFixReport FixPurses(bool dryRun);

} // namespace pool
} // namespace TortoiseBots
