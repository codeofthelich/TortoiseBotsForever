// Standalone table test of the prekill refusal (forever/src/host/run/TbRunPrekillPure.h): no game types, no server.
//   g++ -std=c++17 -Wall -Wextra -I. tools/test_run_prekill_pure.cpp -o /tmp/test_run_prekill_pure && /tmp/test_run_prekill_pure
//
// What it pins: a prekill is refused by the leader's own live run and by another leader's live run in the same instance copy, and
// allowed while only other groups' runs are active in other copies. The leader's own run is reported over a same-instance run.
#include "forever/src/host/run/TbRunPrekillPure.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace TortoiseBots::run;

namespace
{
int failures = 0;
int checks = 0;

void Check(bool ok, std::string const& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

prekill::LiveRun Run(bool sameLeader, char const* name, std::uint32_t mapId, std::uint32_t instanceId)
{
    prekill::LiveRun run;
    run.sameLeader = sameLeader;
    run.leaderName = name;
    run.mapId = mapId;
    run.instanceId = instanceId;
    return run;
}

prekill::Site Site(std::uint32_t mapId, std::uint32_t instanceId)
{
    prekill::Site site;
    site.mapId = mapId;
    site.instanceId = instanceId;
    return site;
}
} // namespace

int main()
{
    // No live run: nothing to refuse.
    {
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), {});
        Check(!b.blocked, "no runs: allowed");
    }

    // This leader's own run, in another instance copy (its leader walked off and the run has not ended): refused, named as its own.
    {
        std::vector<prekill::LiveRun> const runs = {Run(true, "Warbear", 234, 11)};
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), runs);
        Check(b.blocked, "own run: refused");
        Check(b.sameLeader, "own run: reported as the leader's own");
        Check(b.leaderName == "Warbear", "own run: names the leader");
    }

    // Another group's run in this leader's instance copy: refused; the prekill would kill under that run.
    {
        std::vector<prekill::LiveRun> const runs = {Run(false, "Otherlead", 234, 77)};
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), runs);
        Check(b.blocked, "same instance: refused");
        Check(!b.sameLeader, "same instance: reported as another leader");
        Check(b.leaderName == "Otherlead", "same instance: names that leader");
    }

    // Another group's run in another copy of the same map: allowed (the shared test server case).
    {
        std::vector<prekill::LiveRun> const runs = {Run(false, "Otherlead", 234, 12)};
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), runs);
        Check(!b.blocked, "other instance: allowed");
    }

    // The same instance number on another map is another place: allowed.
    {
        std::vector<prekill::LiveRun> const runs = {Run(false, "Otherlead", 235, 77)};
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), runs);
        Check(!b.blocked, "other map: allowed");
    }

    // Several runs: the same copy is found though an earlier one is elsewhere, and the leader's own run wins over it.
    {
        std::vector<prekill::LiveRun> const runs = {Run(false, "Farlead", 234, 12), Run(false, "Neighbor", 234, 77)};
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), runs);
        Check(b.blocked && b.leaderName == "Neighbor", "several runs: the same copy blocks");
    }
    {
        std::vector<prekill::LiveRun> const runs = {Run(false, "Neighbor", 234, 77), Run(true, "Warbear", 234, 11)};
        prekill::Blocker const b = prekill::FindBlocker(Site(234, 77), runs);
        Check(b.blocked && b.sameLeader && b.leaderName == "Warbear", "several runs: the leader's own run wins");
    }

    // A run on the plan map in the world (instance 0) is not this leader's copy on a dungeon map.
    {
        std::vector<prekill::LiveRun> const runs = {Run(false, "Worldlead", 0, 0)};
        Check(!prekill::FindBlocker(Site(234, 77), runs).blocked, "world map run: allowed");
    }

    if (failures == 0)
        std::printf("test_run_prekill_pure: ok (%d checks)\n", checks);
    return failures == 0 ? 0 : 1;
}
