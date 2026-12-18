// Slice 6, host package C6: see TbRunTuning.h. Built with TORTOISEBOTS_SLICE1 only.
#include "host/run/TbRunTuning.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "runtime/DungeonRunTuning.h"

#include "Config.h"
#include "Log.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <type_traits>

namespace TortoiseBots
{
namespace run
{
namespace tuning
{

using DungeonRun::FiniteOr;
using DungeonRun::ParsedRestLines;
using DungeonRun::RestLines;
using DungeonRun::RunTuning;
using DungeonRun::SetTuning;

namespace
{

// A value outside its range is clamped to the nearer end and named in the load's one log line.
template <typename T>
T InRange(char const* key, T value, T lo, T hi, std::string& clamped)
{
    T const bounded = std::clamp(value, lo, hi);
    if (bounded == value)
        return bounded;
    if (!clamped.empty())
        clamped += ", ";
    clamped += std::string(key) + "=" + std::to_string(value) + " (" + std::to_string(lo) + "-" + std::to_string(hi) + ")";
    return bounded;
}

// One integer value in its range.
template <typename T>
T Bounded(char const* key, T value, T lo, T hi, std::string& clamped)
{
    static_assert(std::is_integral_v<T>, "a float key goes through BoundedFloat: a clamp passes nan through");
    return InRange(key, value, lo, hi, clamped);
}

// One float value in its range. A key that names no number (nan, inf) is no value to clamp (DungeonRun::FiniteOr: a
// clamp passes nan through, and `level - depth > nan` is never true): the shipped default stands and the key is named
// in the log line, so a nan water depth can never make every depth wadeable.
float BoundedFloat(char const* key, float value, float lo, float hi, float fallback, std::string& clamped)
{
    if (!std::isfinite(value))
    {
        if (!clamped.empty())
            clamped += ", ";
        clamped += std::string(key) + "=" + std::to_string(value) + " (not a number, the default " +
            std::to_string(fallback) + " stands)";
        value = FiniteOr(value, fallback);
    }
    return InRange(key, value, lo, hi, clamped);
}

std::string RestLinesText(RestLines const& lines)
{
    return std::to_string(lines.startHealth) + " " + std::to_string(lines.startHealerMana) + " " +
        std::to_string(lines.startMana) + " " + std::to_string(lines.endHealth) + " " +
        std::to_string(lines.endHealerMana) + " " + std::to_string(lines.endMana);
}

// The six lines ("start health, start healer mana, start mana, end health, end healer mana, end mana"), parsed and
// clamped by the run's own ParseRestLines: a text that is not exactly six numbers keeps the fallback and is named in
// the log line.
void ReadRestLines(char const* key, RestLines const& fallback, RestLines& out, std::string& clamped)
{
    std::string const text = sConfigMgr->GetStringDefault(key, RestLinesText(fallback));
    ParsedRestLines const parsed = DungeonRun::ParseRestLines(text);
    if (!parsed.ok)
    {
        if (!clamped.empty())
            clamped += ", ";
        clamped += std::string(key) + "=\"" + text + "\" (not six numbers, none kept)";
        out = fallback;
        return;
    }
    if (parsed.clamped)
    {
        if (!clamped.empty())
            clamped += ", ";
        clamped += std::string(key) + "=\"" + text + "\" (each 1-100, an end at least its start)";
    }
    out = parsed.lines;
}

// A key in seconds, kept in milliseconds like the run's own clocks.
std::uint32_t SecondsOf(char const* key, std::uint32_t fallbackMs, std::int32_t lo, std::int32_t hi, std::string& clamped)
{
    std::int32_t const sec = Bounded<std::int32_t>(key, sConfigMgr->GetIntDefault(key, std::int32_t(fallbackMs / 1000u)),
        lo, hi, clamped);
    return std::uint32_t(sec) * 1000u;
}

} // namespace

void LoadConfig()
{
    RunTuning const defaults{};
    RunTuning tuning = defaults;
    std::string clamped;

    tuning.restCapMs = SecondsOf("TortoiseBots.Run.RestCapSec", defaults.restCapMs, 10, 600, clamped);
    tuning.patrolWaitMs = SecondsOf("TortoiseBots.Run.PatrolWaitSec", defaults.patrolWaitMs, 5, 600, clamped);
    tuning.patrolPullCycleMs = SecondsOf("TortoiseBots.Run.PatrolLapSec", defaults.patrolPullCycleMs, 10, 600, clamped);
    tuning.patrolLapMaxWaitMs = SecondsOf("TortoiseBots.Run.PatrolWaitCapSec", defaults.patrolLapMaxWaitMs, 60, 3600, clamped);
    tuning.pullStallMs = SecondsOf("TortoiseBots.Run.PullStallSec", defaults.pullStallMs, 30, 1800, clamped);
    tuning.idleStallMs = SecondsOf("TortoiseBots.Run.IdleStallSec", defaults.idleStallMs, 30, 1800, clamped);
    tuning.walkMovingCapMs = SecondsOf("TortoiseBots.Run.WalkMovingCapSec", defaults.walkMovingCapMs, 30, 1800, clamped);
    tuning.standHoldRecallMs = SecondsOf("TortoiseBots.Run.StandHoldRecallSec", defaults.standHoldRecallMs, 0, 20, clamped);
    tuning.stealthPassedDeadClear = sConfigMgr->GetBoolDefault("TortoiseBots.Run.StealthPassedDeadClear", defaults.stealthPassedDeadClear);
    tuning.walkFloorHealthPct = std::uint32_t(Bounded<std::int32_t>("TortoiseBots.Run.WalkFloorHealthPct",
        sConfigMgr->GetIntDefault("TortoiseBots.Run.WalkFloorHealthPct", std::int32_t(defaults.walkFloorHealthPct)), 1, 100, clamped));
    tuning.deepUnitYd = BoundedFloat("TortoiseBots.Run.DeepUnitYd",
        sConfigMgr->GetFloatDefault("TortoiseBots.Run.DeepUnitYd", defaults.deepUnitYd), 1.0f, 20.0f, defaults.deepUnitYd,
        clamped);
    tuning.wadeDepthYd = BoundedFloat("TortoiseBots.Run.WadeDepthYd",
        sConfigMgr->GetFloatDefault("TortoiseBots.Run.WadeDepthYd", defaults.wadeDepthYd), 0.5f, 5.0f, defaults.wadeDepthYd,
        clamped);
    ReadRestLines("TortoiseBots.Run.RestLines", defaults.restLines, tuning.restLines, clamped);
    ReadRestLines("TortoiseBots.Run.LightRestLines", defaults.lightRestLines, tuning.lightRestLines, clamped);

    if (!clamped.empty())
        TC_LOG_WARN("tortoisebots", "TortoiseBots: run tuning clamped ({}); a value outside its range is clamped, never refused", clamped);
    SetTuning(tuning);
}

} // namespace tuning
} // namespace run
} // namespace TortoiseBots

#endif
