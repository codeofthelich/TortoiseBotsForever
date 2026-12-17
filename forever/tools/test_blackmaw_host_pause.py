"""Run the host slot read and pre-Tick loot refusal against the real run policy."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'forever/src/host/run'


class BlackmawHostPause(unittest.TestCase):
    @unittest.skipUnless(shutil.which('g++'), 'requires g++')
    def test_first_read_loot_pause(self):
        party = (HOST / 'TbRunFacts.cpp').read_text().split('void ReadParty(', 1)[1]
        read = party[party.index('auto const* step = DungeonRun::Current(c.rec->run);'):
                     party.index('auto const* stand = crossing')]
        host = (HOST / 'TbRun.cpp').read_text()
        loot = host[host.index('if (std::string methodWhy; !tasks::RunLootMethodOk(facts.lootMethod,'):
                    host.index('SnapshotStepFacts(rec, facts);')]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'checkpoint'
            subprocess.run(['g++', '-std=c++17', '-I.', '-Iruntime', '-x', 'c++', '-', '-o', exe],
                           cwd=ROOT, input=DRIVER.replace('HOST_READ', read).replace('HOST_LOOT', loot),
                           text=True, check=True)
            subprocess.run([exe], cwd=tmp, check=True)


# Stand in for the world objects, telemetry and final teleport only. Each host
# call starts with fresh facts, so no snapshot can leak through a resume.
DRIVER = r"""
#include "runtime/DungeonRunPolicy.h"
#include "forever/src/host/run/TbRunTasksPure.h"
#include <cassert>
namespace DungeonRun = TortoiseBots::DungeonRun;
using namespace DungeonRun;
namespace TortoiseBots::run::tasks { void Cancel(int) {} }
namespace tasks = TortoiseBots::run::tasks;
using ObjectGuid = std::uint64_t;
ObjectGuid GuidKeyCompat(ObjectGuid id) { return id; }
struct Rec { Run run; int leader = 11, ticks = 0, sends = 0; };
void PauseWith(Rec&, const char*) {}
void Observe(Rec&, unsigned, Facts*) {}

void host(Rec& rec, ObjectGuid partner, const ai::PlanStep& at, int loot)
{
    auto& run = rec.run;
    unsigned nowMs = 1000;
    struct { Rec* rec; } c{&rec};
    std::vector<ObjectGuid> order{11, partner};
    Facts facts;
    auto& f = facts;
    HOST_READ
    f.total = f.alive = 2;
    f.leadX = at.x; f.leadY = at.y; f.leadZ = at.z;
    for (auto id : order)
    {
        MemberFact m;
        m.portalGuid = id;
        m.x = at.x; m.y = at.y; m.z = at.z; m.yd = 0;
        f.members.push_back(m);
    }
    facts.lootMethod = loot;
    HOST_LOOT
    ++rec.ticks;
    if (Tick(run, facts) == "portal")
        tasks::BringPortalParty(run.portalMembers, order, order.front(), [](auto id){ return id; },
                               [](auto){ return true; }, [&](auto){ ++rec.sends; return true; });
}

int main()
{
    ai::DungeonPlan plan;
    plan.name = "blackmaw_hold"; plan.map = 2974;
    ai::PlanStep hall, landing, next;
    hall.kind = ai::PlanStepKind::Boss; hall.entry = 247207;
    hall.x = 3479.572f; hall.y = 2961.972f; hall.z = 136.644f;
    landing.kind = ai::PlanStepKind::Portal; landing.radius = 8;
    landing.x = 3508; landing.y = 3030; landing.z = -60.687f;
    next.kind = ai::PlanStepKind::Move;
    for (auto mode : {ai::kPlanFlagPartyBring, ai::kPlanFlagLandingOnly})
    {
        landing.flags = mode;
        plan.steps = {hall, landing, next};
        Rec rec{Start(&plan, 1)};
        auto& r = rec.run;
        host(rec, 22, hall, tasks::RC::kLootFfa);
        assert(!rec.ticks && !rec.sends && r.state == State::Paused);
        auto resume = [&](ObjectGuid partner, const ai::PlanStep& at)
        {
            std::string why;
            LeadSpot spot;
            spot.read = spot.alive = spot.onPlanMap = true;
            spot.x = at.x; spot.y = at.y; spot.z = at.z;
            assert(tasks::RunLootMethodOk(tasks::RC::kLootGroup, why));
            assert(ResumeChecked(r, spot, why));
            host(rec, partner, at, tasks::RC::kLootGroup);
        };
        if (mode == ai::kPlanFlagPartyBring)
        {
            resume(33, hall);
            assert(!rec.sends && r.state == State::Paused && r.step == 1);
        }
        resume(33, landing);
        assert(!rec.sends && r.state == State::Paused && r.step == 1);
        assert((r.portalMembers == std::vector<ObjectGuid>{11, 22}));
        if (mode == ai::kPlanFlagPartyBring)
        {
            resume(22, hall);
            assert(rec.sends == 2 && r.step == 1);
            host(rec, 22, landing, tasks::RC::kLootGroup);
        }
        else
            resume(22, landing);
        assert(r.step == 2 && r.portalMembers.empty());
    }
}
"""

if __name__ == '__main__':
    unittest.main()
