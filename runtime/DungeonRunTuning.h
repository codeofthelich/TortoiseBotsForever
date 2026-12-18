#pragma once

// The run leader's live tuning (`TortoiseBots.Run.*`, forever/conf/tortoisebots.conf.dist): the numbers the run reads at
// the point of use, so `.reload config` reaches a run that is already walking. The config load and the runs both happen
// on the world thread (TbScripts.cpp OnConfigLoad and the WorldScript update that calls run::Update), so the struct is
// plain and there is no atomic: no tick ever shares it with another thread.
//
// Every default here is the constant of the same rule (DungeonRunPolicy.h, and kSwimDepthYd in TbRunLiquid.h), and a
// static_assert beside each constant fails the build when the two drift. The constants stay the documentation of the
// value the run ships with; only their uses read this struct.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>

namespace TortoiseBots
{
namespace DungeonRun
{

// Rest gate: it starts when someone is below a "start" line after a fight or before a step, and ends when everybody is
// at the "end" line (or at the rest cap).
struct RestLines
{
    std::uint32_t startHealth = 80, startHealerMana = 50, startMana = 35;
    std::uint32_t endHealth = 90, endHealerMana = 80, endMana = 60;
};

constexpr bool operator==(RestLines const& a, RestLines const& b)
{
    return a.startHealth == b.startHealth && a.startHealerMana == b.startHealerMana && a.startMana == b.startMana &&
        a.endHealth == b.endHealth && a.endHealerMana == b.endHealerMana && a.endMana == b.endMana;
}

constexpr bool operator!=(RestLines const& a, RestLines const& b)
{
    return !(a == b);
}

// A `RestLines` or `LightRestLines` config text: exactly six integers and nothing else (`TortoiseBots.Run.RestLines`).
// ok is false for any other text (too few, a word, a fraction, a seventh number): the caller keeps the fallback. Each
// value is read signed, so a negative is clamped to 1 and never wraps to 100; clamped is true when a value was out of
// 1-100 or an end line was raised to its start line.
struct ParsedRestLines
{
    bool ok = false;
    bool clamped = false;
    RestLines lines{};
};

inline ParsedRestLines ParseRestLines(std::string const& text)
{
    ParsedRestLines parsed;
    std::int64_t raw[6] = {};
    std::istringstream in(text);
    std::size_t got = 0;
    while (got < 6 && (in >> raw[got]))
        ++got;
    std::string extra;
    if (got != 6 || (in.clear(), in >> extra))
        return parsed;
    std::int64_t pct[6] = {};
    for (std::size_t i = 0; i < 6; ++i)
        pct[i] = std::clamp<std::int64_t>(raw[i], 1, 100);
    RestLines lines{static_cast<std::uint32_t>(pct[0]), static_cast<std::uint32_t>(pct[1]),
        static_cast<std::uint32_t>(pct[2]), static_cast<std::uint32_t>(pct[3]), static_cast<std::uint32_t>(pct[4]),
        static_cast<std::uint32_t>(pct[5])};
    lines.endHealth = std::max(lines.endHealth, lines.startHealth);
    lines.endHealerMana = std::max(lines.endHealerMana, lines.startHealerMana);
    lines.endMana = std::max(lines.endMana, lines.startMana);
    parsed.ok = true;
    parsed.clamped = pct[0] != raw[0] || pct[1] != raw[1] || pct[2] != raw[2] || pct[3] != raw[3] ||
        pct[4] != raw[4] || pct[5] != raw[5] || lines.endHealth != static_cast<std::uint32_t>(pct[3]) ||
        lines.endHealerMana != static_cast<std::uint32_t>(pct[4]) || lines.endMana != static_cast<std::uint32_t>(pct[5]);
    parsed.lines = lines;
    return parsed;
}

// A float tuning number read from its key: a key can name no number (nan, inf), and a clamp passes nan through: a nan
// water depth would make every depth wadeable (`level - depth > nan` is never true). A value that is not finite is no
// value at all, so the shipped default stands; the host names the key in its one log line.
inline float FiniteOr(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

struct RunTuning
{
    RestLines restLines{80, 50, 35, 90, 80, 60};         // TortoiseBots.Run.RestLines
    RestLines lightRestLines{60, 35, 25, 75, 60, 45};    // TortoiseBots.Run.LightRestLines
    std::uint32_t walkFloorHealthPct = 50;               // TortoiseBots.Run.WalkFloorHealthPct
    std::uint32_t restCapMs = 60000;                     // TortoiseBots.Run.RestCapSec
    std::uint32_t patrolWaitMs = 60000;                  // TortoiseBots.Run.PatrolWaitSec
    std::uint32_t patrolPullCycleMs = 90000;             // TortoiseBots.Run.PatrolLapSec
    std::uint32_t patrolLapMaxWaitMs = 1800000;          // TortoiseBots.Run.PatrolWaitCapSec
    std::uint32_t pullStallMs = 180000;                  // TortoiseBots.Run.PullStallSec
    std::uint32_t idleStallMs = 90000;                   // TortoiseBots.Run.IdleStallSec
    std::uint32_t walkMovingCapMs = 120000;              // TortoiseBots.Run.WalkMovingCapSec
    float deepUnitYd = 5.0f;                             // TortoiseBots.Run.DeepUnitYd
    float wadeDepthYd = 2.03128f;                        // TortoiseBots.Run.WadeDepthYd
    std::uint32_t standHoldRecallMs = 0;                 // TortoiseBots.Run.StandHoldRecallSec (0: off)
    bool stealthPassedDeadClear = false;                 // TortoiseBots.Run.StealthPassedDeadClear (off: a walked-past stealthed row stays unpulled after it dies)
};

constexpr bool operator==(RunTuning const& a, RunTuning const& b)
{
    return a.restLines == b.restLines && a.lightRestLines == b.lightRestLines &&
        a.walkFloorHealthPct == b.walkFloorHealthPct && a.restCapMs == b.restCapMs &&
        a.patrolWaitMs == b.patrolWaitMs && a.patrolPullCycleMs == b.patrolPullCycleMs &&
        a.patrolLapMaxWaitMs == b.patrolLapMaxWaitMs && a.pullStallMs == b.pullStallMs &&
        a.idleStallMs == b.idleStallMs && a.walkMovingCapMs == b.walkMovingCapMs &&
        a.deepUnitYd == b.deepUnitYd && a.wadeDepthYd == b.wadeDepthYd &&
        a.standHoldRecallMs == b.standHoldRecallMs && a.stealthPassedDeadClear == b.stealthPassedDeadClear;
}

constexpr bool operator!=(RunTuning const& a, RunTuning const& b)
{
    return !(a == b);
}

// The one live tuning: written by the host's config load, read by every run at the point of use. World thread only.
inline RunTuning& TuningRw()
{
    static RunTuning tuning;
    return tuning;
}

inline RunTuning const& Tuning()
{
    return TuningRw();
}

inline void SetTuning(RunTuning const& tuning)
{
    TuningRw() = tuning;
}

// Nothing was changed: `.tb run status all` prints `tuning=default|custom` from this.
inline bool IsDefault(RunTuning const& tuning)
{
    return tuning == RunTuning();
}

} // namespace DungeonRun
} // namespace TortoiseBots
