"""Exercise the host's actual cast scan and fight-end branch with fake world objects."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'forever/src/host/run'


class FactsRegistry(unittest.TestCase):
    def test_one_row_per_field(self):
        # verify_all runs the Python suite, but the standalone RFC reader is a separate gate.
        header = (ROOT / 'runtime/DecisionCaptureFields.gen.h').read_text()
        macro = next(line for line in header.splitlines() if line.startswith('#define TB_DCAP_FIELDS_Facts('))
        declared = re.findall(r'X\((\w+)\)', macro) + ['pointLiquid', 'lootAheadPackUnits']
        table = (ROOT / 'forever/docs/RUN-S6-F-FIELDS.tsv').read_text().splitlines()
        self.assertCountEqual(declared, [line.split('\t')[0] for line in table[1:]])


class BlackmawFight(unittest.TestCase):
    @unittest.skipUnless(shutil.which('g++'), 'requires g++')
    def test_combat_observer(self):
        scan = (HOST / 'TbRunFacts.cpp').read_text().split('void AddEngaged(', 1)[1]
        scan = scan[scan.index('bool castsAtParty ='):scan.index('e.reachesTarget =')]
        observe = (HOST / 'TbRun.cpp').read_text().split('void Observe(RunRec&', 1)[1]
        observe = observe.rsplit('rec.seenPhase = run.phase;', 1)[1].split('// #809: a member out', 1)[0]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'combat'
            subprocess.run(['g++', '-std=c++17', '-I.', '-Iruntime', '-x', 'c++', '-', '-o', exe],
                           cwd=ROOT, input=DRIVER.replace('HOST_SCAN', scan).replace('HOST_OBSERVE', observe),
                           text=True, check=True)
            for case in ('eat', 'fallen', 'duplicate', 'gone', 'grace'):
                with self.subTest(case=case):
                    subprocess.run([exe, case], cwd=tmp, check=True)


DRIVER = r"""
#include "runtime/DungeonRunPolicy.h"
#include <cassert>
namespace DungeonRun = TortoiseBots::DungeonRun;
using namespace DungeonRun;
struct Rec {
    Run run;
    bool seenCombat = false, fightEndPending = false;
    std::string fightEndWhy;
    Run::FightShape observedFight;
    bool clawbertEatCast = false, clawbertEatLogged = false;
    int eats = 0, ends = 0;
    std::string last;
};
void Note(Rec& rec, unsigned, std::string kind, int, std::string why)
{
    if (kind == "clawbert-eat") ++rec.eats;
    if (kind == "fight-end") { ++rec.ends; rec.last = why; }
}
void observe(Rec& rec, Facts* f)
{
    int current = 0;
    unsigned nowMs = 1000;
    HOST_OBSERVE
}
enum CurrentSpellTypes { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL, CURRENT_AUTOREPEAT_SPELL };
struct Spell { unsigned Id; const Spell* GetSpellInfo() const { return this; } };
int SpellUnitTargetGuidCompat(const Spell*) { return 0; }
struct Unit {
    Spell spell; unsigned map; unsigned GetMapId() const { return map; }
    Spell* GetCurrentSpell(CurrentSpellTypes t) { return t == CURRENT_GENERIC_SPELL ? &spell : nullptr; }
};
void scan(Rec& rec, unsigned entry, unsigned spell, unsigned map)
{
    struct { Rec* rec; std::set<int> partyGuids; } c{&rec, {}};
    struct { unsigned entry; } e{entry};
    Unit mob{{spell}, map};
    Unit* other = &mob;
    HOST_SCAN
}
int main(int, char** argv)
{
    Rec rec;
    ai::DungeonPlan plan;
    plan.map = 2974;
    ai::PlanStep boss;
    boss.kind = ai::PlanStepKind::Boss; boss.entry = 247207; boss.radius = 40;
    plan.steps = {boss, boss};
    rec.run = Start(&plan);
    rec.run.restDue = false;
    Facts f;
    f.total = f.alive = 5;
    f.seen = f.anyInCombat = f.engagedRead = true;
    UnitFact u;
    u.entry = 247207; u.guid = 42; u.health = 70; u.maxHealth = 100;
    f.engagedUnits = f.units = {u};
    std::string test = argv[1];
    if (test == "eat")
    {
        scan(rec, 247996, 1245095, 2974);
        scan(rec, 247207, 1244951, 2974);
        scan(rec, 247207, 1245095, 1);
        observe(rec, &f);
        assert(rec.eats == 0);
        for (int i = 0; i < 8; ++i) { scan(rec, 247207, 1245095, 2974); observe(rec, &f); }
        assert(rec.eats == 1);
        f.anyInCombat = false;
        observe(rec, &f);
        f.anyInCombat = true;
        scan(rec, 247207, 1245095, 2974);
        observe(rec, &f);
        assert(rec.eats == 2);
        return 0;
    }
    Tick(rec.run, f);
    observe(rec, &f);
    f.anyInCombat = false;
    f.engagedUnits.clear(); f.units.clear();
    if (test == "grace")
    {
        rec.run.fightGraceOn = true;
        observe(rec, &f);
        assert(!rec.ends);
        rec.run.fightGraceOn = false;
        rec.run.fightShapeReady = true;
        rec.run.fightShape.kills = 1;
        observe(rec, &f);
    }
    else
    {
        f.dead = 1; f.alive = 4; f.leadAlive = false;
        f.bossOwnDead = true;
        f.bossCorpseGuid = test == "gone" ? 999 : 42;
        if (test != "fallen")
        {
            f.stepFightRead = true;
            f.stepFightUnits.push_back({42, test == "gone" ? OwnUnitState::Gone : OwnUnitState::Dead});
        }
        Tick(rec.run, f);
        assert(rec.run.regroup);
        observe(rec, &f);
    }
    assert(rec.ends == 1 && rec.last.find("247207") != std::string::npos);
    assert(rec.last.find(test == "gone" ? "kills 0" : "kills 1") != std::string::npos);
    f.anyInCombat = true; f.stepFightUnits.clear(); f.bossCorpseGuid = 0;
    observe(rec, &f);
    f.anyInCombat = false;
    observe(rec, &f);
    assert(rec.ends == 2 && rec.last.find("engaged none") != std::string::npos);
}
"""

if __name__ == '__main__':
    unittest.main()
