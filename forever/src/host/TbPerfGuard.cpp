#include "host/TbPerfGuard.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>

#include "Config.h"
#include "Log.h"

namespace TortoiseBots
{
namespace perfguard
{
namespace
{
std::atomic<std::uint32_t> g_slowStepMs{250};
std::atomic<std::uint32_t> g_watchdogMs{5000};

// The published mark and the world thread's copy of it (the writer is the world thread alone).
Cell g_cell;
Mark g_mark;

// The step in progress: how long each mark has been running, and the bot's memory for the rate limit.
SlowStepTracker g_tracker;
std::int64_t* g_lastSlowLogMs = nullptr;

// The completed passes' path/travel maxima and slowest pass, and the far-teleport ack queue (both world
// thread only; the pass opens and closes them).
WindowCounters g_counters;
AckLimiter g_ackLimiter;

// When the mark running in the pass began: each change closes the stretch and offers it to the pass's
// longest-work record, so `worst=` names the slowest piece of work, not the mark left at the pass's end.
std::int64_t g_markStartMs = 0;

// The pass: the start time is published before the flag, so a reader that sees the flag also sees it.
std::atomic<std::int64_t> g_passStartMs{0};
// Bumped when a pass begins and when it ends: a value that did not change across a sample belongs to
// the pass the sample was taken in, even if the active flag was read at a different moment.
std::atomic<std::uint64_t> g_passEpoch{0};
std::atomic<bool> g_passActive{false};

// Set only on the thread that opened the pass (the world thread). A path query on a travel partition's
// background thread reaches the nested markers too; it must not write the world thread's mark.
thread_local bool t_inPass = false;

std::thread g_thread;
std::mutex g_waitMutex;
std::condition_variable g_wait;
bool g_stop = false;
bool g_started = false;

std::int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Commit()
{
    if (Recording())
        Publish(g_cell, g_mark);
}

void ClearMark()
{
    g_mark = Mark();
    if (Recording())
        Publish(g_cell, g_mark);
}

std::uint32_t ConfigMs(char const* key, std::int32_t fallback)
{
    return static_cast<std::uint32_t>(std::clamp<std::int32_t>(sConfigMgr->GetIntDefault(key, fallback), 0, 600000));
}

// The mark is about to be replaced, so the work it names has ended. The line (at most one per bot per
// 10 s) names that work, not whatever cheap phase the step went on to run.
void CloseSpan(std::int64_t nowMs)
{
    if (!g_lastSlowLogMs)
        return;
    std::uint32_t ms = 0;
    if (g_tracker.CloseSpan(nowMs, *g_lastSlowLogMs, ms))
        TC_LOG_INFO("tortoisebots", "{}", Line("BOTSLOW", g_mark, ms));
}

// A nested scope ended: name its own work when it was the slow piece; the enclosing span resumes.
void PopSpan(std::int64_t nowMs)
{
    if (!g_lastSlowLogMs)
        return;
    std::uint32_t ms = 0;
    if (g_tracker.Pop(nowMs, *g_lastSlowLogMs, ms))
        TC_LOG_INFO("tortoisebots", "{}", Line("BOTSLOW", g_mark, ms));
}

// The mark changed at `nowMs`: the stretch that just ended is a candidate for the pass's slowest work.
void NoteMark(std::int64_t nowMs)
{
    if (!Recording())
        return;
    std::int64_t const elapsedMs = nowMs - g_markStartMs;
    g_markStartMs = nowMs;
    if (elapsedMs < 0)
        return;
    g_counters.NoteStep(static_cast<std::uint32_t>(std::min<std::int64_t>(elapsedMs, 4294967295LL)), g_mark);
}

// The step alone changes without closing the span: the system is part of the work already running.
void SetStepNow(char const* step)
{
    if (!t_inPass || !Recording())
        return;
    std::int64_t const now = NowMs();
    NoteMark(now);
    CopyField(g_mark.step, kStepLen, step);
    Commit();
}

// The watchdog: reads the pass state and the mark only, so it reports while the world thread is stuck.
void WatchdogLoop()
{
    std::unique_lock<std::mutex> lock(g_waitMutex);
    std::int64_t nextReportMs = 0;
    std::uint64_t passSeen = 0;
    while (!g_stop)
    {
        g_wait.wait_for(lock, std::chrono::milliseconds(500), [] { return g_stop; });
        if (g_stop)
            break;
        lock.unlock();

        std::uint64_t const epoch = g_passEpoch.load(std::memory_order_acquire);
        if (epoch != passSeen)
        {
            passSeen = epoch;
            nextReportMs = 0;
        }
        WatchdogRule rule;
        rule.thresholdMs = g_watchdogMs.load(std::memory_order_relaxed);
        if (rule.thresholdMs && g_passActive.load(std::memory_order_acquire))
        {
            std::int64_t const now = NowMs();
            std::int64_t const elapsed = now - g_passStartMs.load(std::memory_order_relaxed);
            std::uint32_t const passElapsedMs = elapsed > 0 ? static_cast<std::uint32_t>(std::min<std::int64_t>(elapsed, std::numeric_limits<std::int32_t>::max())) : 0;
            if (passElapsedMs > rule.thresholdMs)
            {
                Mark const mark = Snapshot(g_cell);
                // A pass that ended (or a new one that began) while the mark was copied must not be
                // reported with this pass's time: one counter covers both, so the check cannot pair an old
                // generation with a new pass's active flag.
                if (g_passEpoch.load(std::memory_order_acquire) != epoch)
                    nextReportMs = 0;
                else if (rule.ShouldReport(passElapsedMs, now, nextReportMs))
                    TC_LOG_WARN("tortoisebots", "{}", Line("BOTHANG", mark, passElapsedMs));
            }
        }
        else
            nextReportMs = 0;

        lock.lock();
    }
}
} // namespace

void LoadConfig()
{
    g_slowStepMs.store(ConfigMs("AiPlayerbot.PerfSlowStepMs", 250));
    g_watchdogMs.store(ConfigMs("AiPlayerbot.PerfWatchdogMs", 5000));
    bool const record = g_slowStepMs.load() != 0 || g_watchdogMs.load() != 0;
    g_record.store(record);
    if (!record)
    {
        Publish(g_cell, Mark());
        g_counters.Reset();
    }
}

void Start()
{
    if (g_started)
        return;
    g_started = true;
    {
        std::lock_guard<std::mutex> lock(g_waitMutex);
        g_stop = false;
    }
    g_thread = std::thread(WatchdogLoop);
}

void Stop()
{
    if (!g_started)
        return;
    {
        std::lock_guard<std::mutex> lock(g_waitMutex);
        g_stop = true;
    }
    g_wait.notify_all();
    if (g_thread.joinable())
        g_thread.join();
    g_started = false;
}

PassScope::PassScope()
{
    t_inPass = true;
    std::int64_t const now = NowMs();
    g_passStartMs.store(now, std::memory_order_relaxed);
    g_passActive.store(true, std::memory_order_release);
    g_passEpoch.fetch_add(1, std::memory_order_release);
    g_counters.BeginPass();
    g_ackLimiter.BeginPass();
    ClearMark();
    g_markStartMs = now;
    Work("pass", "botmgr", "");
}

PassScope::~PassScope()
{
    std::int64_t const now = NowMs();
    std::int64_t const elapsedMs = now - g_passStartMs.load(std::memory_order_relaxed);
    if (Recording())
    {
        std::uint32_t const elapsed = elapsedMs > 0
            ? static_cast<std::uint32_t>(std::min<std::int64_t>(elapsedMs, 4294967295LL)) : 0;
        NoteMark(now);   // the work the pass ended in still counts as its slowest stretch
        g_counters.EndPass(elapsed);
    }
    g_passActive.store(false, std::memory_order_release);
    g_passEpoch.fetch_add(1, std::memory_order_release);
    ClearMark();
    t_inPass = false;
}

void Work(char const* phase, char const* step, char const* detail)
{
    if (!t_inPass || !Recording())
        return;
    std::int64_t const now = NowMs();
    CloseSpan(now);
    NoteMark(now);
    CopyField(g_mark.phase, kPhaseLen, phase);
    CopyField(g_mark.step, kStepLen, step);
    CopyField(g_mark.detail, kDetailLen, detail);
    Commit();
}

std::uint32_t SlowStepMs()
{
    return g_slowStepMs.load(std::memory_order_relaxed);
}

void TeleportStep(char const* step, std::uint32_t mapId, std::uint32_t instanceId, bool created, std::uint32_t ms)
{
    if (!t_inPass || !Recording() || !g_lastSlowLogMs)
        return;
    SlowStepRule rule;
    rule.thresholdMs = g_slowStepMs.load(std::memory_order_relaxed);
    if (!rule.ShouldLog(ms, NowMs(), *g_lastSlowLogMs))
        return;
    TC_LOG_INFO("tortoisebots", "{}", TeleportLine(g_mark.bot, step, mapId, instanceId, created, ms));
}

void SetFarTeleportAcksPerPass(std::uint32_t limit)
{
    g_ackLimiter.limit = std::min<std::uint32_t>(limit, 20);
}

std::uint32_t FarTeleportAckLimit()
{
    return g_ackLimiter.limit;
}

bool MayAckFarTeleport(std::uint32_t guidLow)
{
    return g_ackLimiter.MayAck(guidLow);
}

void ForgetFarTeleportAck(std::uint32_t guidLow)
{
    g_ackLimiter.Forget(guidLow);
}

WindowCounters Counters()
{
    return g_counters;
}

void ResetCounters()
{
    g_counters.Reset();
}

ScopedStep::ScopedStep(char const* step)
{
    if (!t_inPass || !Recording())
        return;
    std::memcpy(_step, g_mark.step, kStepLen);
    _active = true;
    g_counters.CountStep(step);
    _nested = g_tracker.Push(NowMs());
    SetStepNow(step);
}

ScopedStep::~ScopedStep()
{
    if (!_active)
        return;
    if (_nested)
        PopSpan(NowMs());
    SetStepNow(_step);
}

ScopedWork::ScopedWork(char const* phase, char const* step, char const* detail)
{
    if (!t_inPass || !Recording())
        return;
    std::memcpy(_phase, g_mark.phase, kPhaseLen);
    std::memcpy(_step, g_mark.step, kStepLen);
    std::memcpy(_detail, g_mark.detail, kDetailLen);
    _active = true;
    std::int64_t const now = NowMs();
    _nested = g_tracker.Push(now);
    NoteMark(now);
    CopyField(g_mark.phase, kPhaseLen, phase);
    CopyField(g_mark.step, kStepLen, step);
    CopyField(g_mark.detail, kDetailLen, detail);
    Commit();
}

ScopedWork::~ScopedWork()
{
    if (!_active)
        return;
    std::int64_t const now = NowMs();
    if (_nested)
        PopSpan(now);
    NoteMark(now);
    std::memcpy(g_mark.phase, _phase, kPhaseLen);
    std::memcpy(g_mark.step, _step, kStepLen);
    std::memcpy(g_mark.detail, _detail, kDetailLen);
    Commit();
}

StepScope::StepScope(std::uint32_t guidLow, char const* bot, std::uint32_t mapId, std::int64_t& lastSlowLogMs)
    : _lastSlowLogMs(lastSlowLogMs)
{
    if (!t_inPass || !Recording())
        return;
    _startMs = NowMs();
    NoteMark(_startMs);   // the work before this bot ends where the bot's step begins
    g_mark = Mark();
    g_mark.guid = guidLow;
    g_mark.mapId = mapId;
    CopyField(g_mark.bot, kBotLen, bot);
    CopyField(g_mark.phase, kPhaseLen, "session");
    CopyField(g_mark.step, kStepLen, "tick");
    Commit();
    _active = true;
    g_tracker.rule.thresholdMs = g_slowStepMs.load(std::memory_order_relaxed);
    g_tracker.Begin(_startMs);
    g_lastSlowLogMs = &_lastSlowLogMs;
}

void StepScope::NoteBot(char const* bot, std::uint32_t mapId)
{
    if (!_active || !t_inPass)
        return;
    CopyField(g_mark.bot, kBotLen, bot);
    g_mark.mapId = mapId;
    Commit();
}

StepScope::~StepScope()
{
    if (!_active)
        return;
    std::int64_t const now = NowMs();
    std::uint32_t ms = 0;
    bool total = false;
    if (g_tracker.End(now, _lastSlowLogMs, ms, total))
        TC_LOG_INFO("tortoisebots", "{}", Line("BOTSLOW", total ? TotalMark(g_mark) : g_mark, ms));
    NoteMark(now);
    // Publish the gap in one write so it never carries the previous bot's identity.
    g_mark = kBotMgrMark;
    Commit();
    g_lastSlowLogMs = nullptr;
    _active = false;
}
} // namespace perfguard
} // namespace TortoiseBots
