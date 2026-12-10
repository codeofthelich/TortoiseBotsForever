#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots { namespace run { namespace tasks { namespace ritual {
constexpr std::uint32_t kGatherMs = 60000;
constexpr std::uint32_t kConfirmMs = 15000;

enum class Phase { Gather, Join, Confirm };
enum class Action { Gather, Use, Wait, Done, Fail };
struct State
{
    Phase phase = Phase::Gather;
    std::uint32_t elapsed = 0;
    std::uint32_t confirmElapsed = 0;
    std::size_t used = 0;
};
struct Observation
{
    bool valid = true;
    bool inCombat = false;
    bool allReady = false;
    bool eventStarted = false;
    bool eventReset = true;
    std::size_t uniqueUsers = 0;
};
struct Decision
{
    Action action;
    char const* reason;
};

// Persistent altars can clear their users during the final use. Only the event
// confirms success; a count threshold or an accepted packet does not.
inline Decision Advance(State& s, Observation const& o, std::size_t required, std::uint32_t dt)
{
    s.elapsed += dt;
    if (!o.valid || required < 2 || required > 5)
        return {Action::Fail, "ritual participants, ownership or target changed"};
    if (o.eventStarted)
        return s.used == required ? Decision{Action::Done, "instance event started"}
                                 : Decision{Action::Fail, "instance event changed before our final use"};
    if (!o.eventReset)
        return {Action::Fail, "instance event is not reset"};
    if (o.inCombat)
        return {Action::Fail, "combat before ritual event confirmation"};
    if (s.elapsed >= kGatherMs + kConfirmMs)
        return {Action::Fail, "ritual task timed out"};
    if (s.phase == Phase::Confirm)
    {
        s.confirmElapsed += dt;
        if (s.confirmElapsed >= kConfirmMs)
            return {Action::Fail, "ritual uses sent but instance event did not start"};
        return {Action::Wait, "waiting for instance event"};
    }
    if (o.uniqueUsers != s.used)
        return {Action::Fail, "altar users changed or a ritual use was refused"};
    if (s.phase == Phase::Gather)
    {
        if (s.elapsed >= kGatherMs)
            return {Action::Fail, "ritual gathering timed out"};
        if (!o.allReady)
            return {Action::Gather, "gathering ritual participants"};
        s.phase = Phase::Join;
    }
    if (!o.allReady)
        return {Action::Fail, "a participant left ritual interaction range"};
    return {Action::Use, "use next participant"};
}

// The core's EncounterState values a ritual reads (InstanceScript.h: NOT_STARTED 0, IN_PROGRESS 1, FAIL 2, DONE 3);
// the host static_asserts them against the core's enum.
constexpr std::uint32_t kEventNotStarted = 0;
constexpr std::uint32_t kEventInProgress = 1;
constexpr std::uint32_t kEventFail = 2;

// An encounter at rest: a ritual may start it. FAIL counts: a script may keep a failed event at FAIL
// for good once it has put it back (Uldaman's Stone Keepers: on FAIL the script respawns every keeper
// frozen and the data stays 2 until the altar sets IN_PROGRESS again). Only accepting NOT_STARTED
// refused every retry of that event as `busy`, and the run looped between the altar and the hold
// (PR #893 live check, Dec 5 2026). A boss still walking home at FAIL (Archaedas) is the run
// policy's to wait out first (RitualStep, kEventResetWaitMs) before it sends the order.
inline bool EventAtRest(std::uint32_t data)
{
    return data == kEventNotStarted || data == kEventFail;
}

// Why BeginRitualTask must not send an altar use for the hold's encounter data, or nullptr.
inline char const* StartRefusal(std::uint32_t data)
{
    return EventAtRest(data) ? nullptr : "The ritual encounter has not reset; no altar use was sent.";
}

// What LookRitual reads from the encounter data each tick.
inline void ObserveEvent(Observation& o, std::uint32_t data, std::uint32_t doneValue)
{
    o.eventStarted = data == kEventInProgress || data == doneValue;
    o.eventReset = EventAtRest(data);
}

// What EndRitual may undo for one member, whatever ended the task (PR #893 review). The gather walk is a `come` order, which
// also puts a combat 'stay' on a bot that is in combat. That stay is the walk's own while the bot's last order is still that
// walk, whether the bot still counts as the ritual's (alive, not stunned or feared, on the lead's map) or not; leaving it to
// ownership left a combat 'stay' nothing ever released after a ritual that ended badly. Only the ritual's own spell
// interrupt needs the bot to be the ritual's and still on the ritual's command.
struct EndCleanup
{
    bool releaseWalk;
    bool interruptCast;
};
inline EndCleanup EndRelease(bool owned, bool sameCommand, std::uint32_t walkSeq, std::uint32_t lastOrderSeq)
{
    return {walkSeq != 0 && lastOrderSeq == walkSeq, owned && sameCommand};
}

inline void Used(State& s, std::size_t required)
{
    ++s.used;
    if (s.used == required) s.phase = Phase::Confirm;
}

// The gather's timeout reason, naming the members that stayed away from the altar and how far from it they stood:
// "ritual gathering timed out (not at the altar: Ulrog 22.7 yd, Ulhun 30.1 yd)". The run policy parses the names
// between the parentheses for its one retry without them (DungeonRunPolicy.h RitualGatherNames/RitualStep).
inline std::string GatherTimeoutText(std::vector<std::pair<std::string, float>> const& away)
{
    if (away.empty())
        return "ritual gathering timed out";
    std::string text = "ritual gathering timed out (not at the altar: ";
    for (std::size_t i = 0; i < away.size(); ++i)
    {
        char yd[32];
        std::snprintf(yd, sizeof yd, "%.1f", away[i].second);
        text += (i ? ", " : "") + away[i].first + " " + yd + " yd";
    }
    text += ")";
    return text;
}
}}}}
