// The per-step current-work marker, the slow-step line and the stall watchdog.
//
// The module pass runs on the world thread; a 6-28 s window in it is a few single huge bot steps and
// nothing said which step. Here every bot update step publishes what it is doing, a piece of work
// inside a step over AiPlayerbot.PerfSlowStepMs writes one BOTSLOW line (at most one per bot per 10 s),
// and a module-owned thread watches the pass and writes BOTHANG (with the published mark) while it runs
// past AiPlayerbot.PerfWatchdogMs.
//
// Threading: everything but Start/Stop runs on the world thread. The watchdog thread only reads atomics
// and the seqlock cell (TbPerfGuardPure.h); it never takes a lock the world thread holds, so it still
// reports when the world thread is stuck. Logging goes through the core log, which the server's other
// threads already write to.
#pragma once

#include "host/TbPerfGuardPure.h"

#include <cstdint>

namespace TortoiseBots
{
namespace perfguard
{
// Reads AiPlayerbot.PerfSlowStepMs (default 250) and AiPlayerbot.PerfWatchdogMs (default 5000), both
// 0 = off. World thread, from the module's config load; a `.reload config` re-reads them.
void LoadConfig();

// The watchdog thread: started with the module (world initialised) and joined on shutdown.
void Start();
void Stop();

// The module's world-tick pass, one WorldScript::OnBeforeMapsUpdate call. Cheap when both keys are off.
class PassScope
{
public:
    PassScope();
    ~PassScope();
    PassScope(PassScope const&) = delete;
    PassScope& operator=(PassScope const&) = delete;
};

// What the pass is doing now: `phase` is session/login/entry/think/engine/pass, `step` the piece of
// work (ai, values, triggers, action, pathfind, travel, movement), `detail` the action or trigger name.
void Work(char const* phase, char const* step, char const* detail);

// AiPlayerbot.PerfSlowStepMs as loaded (0 = off): a caller times a part only when it is on.
std::uint32_t SlowStepMs();

// One half of a far-teleport ack over the threshold: `step` is worldport or teleport-hook, the destination
// map/instance, and `created` when the map object did not exist before the ack. Rate-limited with the bot's
// other BOTSLOW lines.
void TeleportStep(char const* step, std::uint32_t mapId, std::uint32_t instanceId, bool created, std::uint32_t ms);

// AiPlayerbot.FarTeleportAcksPerPass (0 = unlimited): read when the engine config loads.
void SetFarTeleportAcksPerPass(std::uint32_t limit);
std::uint32_t FarTeleportAckLimit();

// True when this bot's far-teleport ack may run in this pass. A false answer leaves the bot being
// teleported (its engine stays idle) for a later pass, in the order the acks became due.
bool MayAckFarTeleport(std::uint32_t guidLow);

// The bot stopped waiting without an ack; it must not hold a place in the queue.
void ForgetFarTeleportAck(std::uint32_t guidLow);

// The completed passes' path/travel maxima and the slowest pass, since the last reset. With both perf keys
// 0 nothing is counted (the scopes return before they count).
WindowCounters Counters();
void ResetCounters();

// A subsystem inside the running work, for the length of the call: a navmesh query inside "follow"
// reads step=pathfind detail=follow while it runs and the caller's step is restored on every return, so
// a quick query cannot leave pathfind behind to be blamed for slower work that follows it. The time it
// takes stays part of the enclosing span: a query inside a slow action does not split that action in two.
class ScopedStep
{
public:
    explicit ScopedStep(char const* step);
    ~ScopedStep();
    ScopedStep(ScopedStep const&) = delete;
    ScopedStep& operator=(ScopedStep const&) = delete;

private:
    // Filled on construction and read only while `_active`: no bytes are zeroed on the hot path.
    char _step[kStepLen];
    bool _nested = false;
    bool _active = false;
};

// The whole mark for the length of one call that must not leave it behind: an explicit action or command
// run inside another step restores the caller's phase, step and detail on every return, and its time is
// part of the enclosing BOTSLOW span. For worst= each stretch competes separately. An action with
// 25 ms before and after a 40 ms pathfind reports pathfind as its longest stretch.
class ScopedWork
{
public:
    ScopedWork(char const* phase, char const* step, char const* detail);
    ~ScopedWork();
    ScopedWork(ScopedWork const&) = delete;
    ScopedWork& operator=(ScopedWork const&) = delete;

private:
    char _phase[kPhaseLen];
    char _step[kStepLen];
    char _detail[kDetailLen];
    bool _nested = false;
    bool _active = false;
};

// One bot's update step. The caller keeps the bot's last BOTSLOW time in its own record; a piece of
// work inside the step over the threshold writes one line, naming that work (or the step's total when
// its pieces each stayed under the threshold).
class StepScope
{
public:
    StepScope(std::uint32_t guidLow, char const* bot, std::uint32_t mapId, std::int64_t& lastSlowLogMs);
    ~StepScope();
    StepScope(StepScope const&) = delete;
    StepScope& operator=(StepScope const&) = delete;

    // The bot's Player exists only after its session's login callback: refresh the name and map then.
    void NoteBot(char const* bot, std::uint32_t mapId);

private:
    std::int64_t _startMs = 0;
    std::int64_t& _lastSlowLogMs;
    bool _active = false;
};
} // namespace perfguard
} // namespace TortoiseBots
