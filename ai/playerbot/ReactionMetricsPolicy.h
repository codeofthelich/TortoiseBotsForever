#pragma once

// #18 reaction metrics (AiPlayerbot.ReactionMetrics): per-role GCD gap tracking and 1-minute aggregation.
//
// Measures the reaction lag from the end of a bot's GCD (or cast/channel bar when longer than the GCD) to the next
// on-GCD cast accepted by the core in combat. Out-of-combat transitions, combat AI turns where nothing on-GCD was
// castable after GCD ended, and stale gaps past kDefaultMaxGcdGapMs are excluded from the latency buckets and
// counted separately. Pure policy/aggregator, no core types; tested by tools/test_reaction_metrics_policy.cpp.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace ai { namespace reaction {

constexpr std::uint32_t kGcdCategory = 133;
constexpr std::uint32_t kDefaultMaxGcdGapMs = 5000;
constexpr std::uint32_t kReportIntervalMs = 60000;

enum class Role : std::uint8_t
{
    Dps = 0,
    Tank = 1,
    Healer = 2,
};

inline char const* RoleName(Role role)
{
    switch (role)
    {
        case Role::Tank:   return "tank";
        case Role::Healer: return "healer";
        case Role::Dps:    return "dps";
    }
    return "dps";
}

// Effective busy duration (ms) for an accepted cast: 0 for off-GCD spells, else max(haste-scaled GCD, cast/channel).
inline std::uint32_t EffectiveBusyMs(std::uint32_t startRecoveryCategory, std::int32_t startRecoveryTime,
    float castSpeedMod, std::int32_t castOrChannelMs)
{
    if (startRecoveryCategory != kGcdCategory || startRecoveryTime <= 0)
        return 0;
    std::int32_t gcd = startRecoveryTime;
    if (gcd >= 1000 && gcd <= 1500)
        gcd = std::min<std::int32_t>(1500, std::max<std::int32_t>(1000, std::int32_t(float(gcd) * castSpeedMod)));
    std::uint32_t const gcdU = gcd > 0 ? std::uint32_t(gcd) : 0u;
    std::uint32_t const castU = castOrChannelMs > 0 ? std::uint32_t(castOrChannelMs) : 0u;
    return std::max(gcdU, castU);
}

struct BucketCounts
{
    std::uint64_t n = 0;
    std::uint64_t sumMs = 0;
    std::uint32_t maxMs = 0;
    std::uint64_t b50 = 0;
    std::uint64_t b100 = 0;
    std::uint64_t b150 = 0;
    std::uint64_t b250 = 0;
    std::uint64_t b500 = 0;
    std::uint64_t gt500 = 0;
    std::uint64_t excludedNoCast = 0;
    std::uint64_t excludedOoc = 0;
    std::uint64_t excludedLong = 0;

    double MeanMs() const
    {
        return n > 0 ? double(sumMs) / double(n) : 0.0;
    }

    void AddSample(std::uint32_t gapMs)
    {
        ++n;
        sumMs += gapMs;
        if (gapMs > maxMs)
            maxMs = gapMs;
        if (gapMs <= 50)
            ++b50;
        else if (gapMs <= 100)
            ++b100;
        else if (gapMs <= 150)
            ++b150;
        else if (gapMs <= 250)
            ++b250;
        else if (gapMs <= 500)
            ++b500;
        else
            ++gt500;
    }
};

class ReactionAggregator
{
public:
    void RecordSample(Role role, std::uint32_t gapMs)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        roles_[Index(role)].AddSample(gapMs);
    }

    void RecordExcludedNoCast(Role role)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++roles_[Index(role)].excludedNoCast;
    }

    void RecordExcludedOoc(Role role)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++roles_[Index(role)].excludedOoc;
    }

    void RecordExcludedLong(Role role)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++roles_[Index(role)].excludedLong;
    }

    std::array<BucketCounts, 3> TakeSnapshot()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::array<BucketCounts, 3> copy = roles_;
        roles_ = {};
        return copy;
    }

    void Clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        roles_ = {};
    }

private:
    static std::size_t Index(Role role)
    {
        std::size_t const idx = std::size_t(role);
        return idx < 3 ? idx : 0u;
    }

    std::mutex mutex_;
    std::array<BucketCounts, 3> roles_{};
};

inline ReactionAggregator& GlobalReactionAggregator()
{
    static ReactionAggregator agg;
    return agg;
}

// Per-bot state tracking when the bot's GCD (or cast bar) finishes and excluding turns with no castable spell
// or out-of-combat transitions.
class BotGcdState
{
public:
    void OnCastAccepted(std::uint32_t nowMs, bool inCombat, std::uint32_t busyMs, Role role, ReactionAggregator& agg,
        std::uint32_t maxTrackedGapMs = kDefaultMaxGcdGapMs)
    {
        if (busyMs == 0)
            return;
        castAcceptedThisTurn_ = true;
        if (armed_)
        {
            if (!inCombat)
            {
                agg.RecordExcludedOoc(role);
            }
            else
            {
                std::int32_t const diff = static_cast<std::int32_t>(nowMs - readyAtMs_);
                std::uint32_t const gapMs = diff > 0 ? std::uint32_t(diff) : 0u;
                if (gapMs > maxTrackedGapMs)
                    agg.RecordExcludedLong(role);
                else
                    agg.RecordSample(role, gapMs);
            }
        }
        if (inCombat)
        {
            armed_ = true;
            readyAtMs_ = nowMs + busyMs;
        }
        else
        {
            armed_ = false;
            readyAtMs_ = 0;
        }
    }

    void OnTurnEnd(std::uint32_t nowMs, bool inCombat, bool alive, bool isCasting, Role role, ReactionAggregator& agg)
    {
        bool const castThisTurn = castAcceptedThisTurn_;
        castAcceptedThisTurn_ = false;
        if (!armed_ || castThisTurn)
            return;
        if (!inCombat || !alive)
        {
            agg.RecordExcludedOoc(role);
            armed_ = false;
            readyAtMs_ = 0;
            return;
        }
        if (!isCasting)
        {
            std::int32_t const diff = static_cast<std::int32_t>(nowMs - readyAtMs_);
            if (diff >= 0)
            {
                agg.RecordExcludedNoCast(role);
                armed_ = false;
                readyAtMs_ = 0;
            }
        }
    }

    void OnCastDelayed(std::uint32_t delayMs)
    {
        if (armed_ && delayMs > 0)
            readyAtMs_ += delayMs;
    }

    void Reset()
    {
        armed_ = false;
        readyAtMs_ = 0;
        castAcceptedThisTurn_ = false;
    }

    bool Armed() const { return armed_; }
    std::uint32_t ReadyAtMs() const { return readyAtMs_; }

private:
    bool armed_ = false;
    std::uint32_t readyAtMs_ = 0;
    bool castAcceptedThisTurn_ = false;
};

inline std::string FormatRoleLine(Role role, BucketCounts const& c)
{
    char meanBuf[32];
    std::snprintf(meanBuf, sizeof(meanBuf), "%.1f", c.MeanMs());
    return std::string("[REACTION] gcd") +
        " role=" + RoleName(role) +
        " n=" + std::to_string(c.n) +
        " mean=" + meanBuf +
        " max=" + std::to_string(c.maxMs) +
        " b50=" + std::to_string(c.b50) +
        " b100=" + std::to_string(c.b100) +
        " b150=" + std::to_string(c.b150) +
        " b250=" + std::to_string(c.b250) +
        " b500=" + std::to_string(c.b500) +
        " gt500=" + std::to_string(c.gt500) +
        " nocast=" + std::to_string(c.excludedNoCast) +
        " ooc=" + std::to_string(c.excludedOoc) +
        " long=" + std::to_string(c.excludedLong);
}

inline std::vector<std::string> FormatWindowLines(std::array<BucketCounts, 3> const& snap)
{
    std::vector<std::string> out;
    for (Role role : { Role::Tank, Role::Healer, Role::Dps })
    {
        BucketCounts const& c = snap[std::size_t(role)];
        if (c.n > 0)
            out.push_back(FormatRoleLine(role, c));
    }
    return out;
}

}} // namespace ai::reaction
