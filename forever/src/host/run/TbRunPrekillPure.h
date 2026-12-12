// The test setup `.tb run prekill <leader> <plan> before <N>` kills units in the leader's instance. On a shared test server several
// groups run at once, each in its own instance copy: a prekill may run while another group's run is active in another copy, because a
// run reads and kills only its own instance. It is refused only by a run that owns what it would kill: this leader's own live run, or
// another leader's live run in this leader's instance copy. Pure: the live runs and where this leader stands come in, a verdict out
// (tools/test_run_prekill_pure.cpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace run
{
namespace prekill
{
// Where the command's leader stands for the plan it kills: the plan map and its instance copy.
struct Site
{
    std::uint32_t mapId = 0;
    std::uint32_t instanceId = 0;
};

// One run that has not ended, as the refusal reads it.
struct LiveRun
{
    bool sameLeader = false;        // the run's leader is the command's leader: its own run
    std::string leaderName;         // named in the refusal
    std::uint32_t mapId = 0;        // the run's plan map
    std::uint32_t instanceId = 0;   // the copy the run is in
};

struct Blocker
{
    bool blocked = false;
    bool sameLeader = false;        // false: another leader, in this leader's instance copy
    std::string leaderName;
};

// The run that refuses the prekill, if any. The leader's own live run always does, whatever copy it is in; another leader's run only
// on the same map and instance copy (another copy holds other units). The leader's own run wins over an earlier same-instance run, so
// the refusal names the run the leader must stop itself.
inline Blocker FindBlocker(Site const& site, std::vector<LiveRun> const& runs)
{
    for (LiveRun const& run : runs)
        if (run.sameLeader)
            return Blocker{true, true, run.leaderName};
    for (LiveRun const& run : runs)
        if (run.mapId == site.mapId && run.instanceId == site.instanceId)
            return Blocker{true, false, run.leaderName};
    return Blocker{};
}
} // namespace prekill
} // namespace run
} // namespace TortoiseBots
