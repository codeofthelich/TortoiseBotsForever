#include "../ai/playerbot/policy/combat/StaleCombatMobPolicy.h"

#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main()
{
    using namespace ai;
    StaleCombatMobFacts f;
    f.alive = true; f.inCombat = true; f.msWithoutVictim = kStaleCombatMobMs;
    CHECK(StaleCombatMobEvades(f));                 // the BFD Threshfin: in combat, no victim, 10 s
    f.msWithoutVictim = kStaleCombatMobMs - 1;
    CHECK(!StaleCombatMobEvades(f) && StaleCombatMobCandidate(f));
    f.msWithoutVictim = 60000;
    f.hasVictim = true;        CHECK(!StaleCombatMobEvades(f)); f.hasVictim = false;
    f.crowdControlled = true;  CHECK(!StaleCombatMobEvades(f)); f.crowdControlled = false;
    f.boss = true;             CHECK(!StaleCombatMobEvades(f)); f.boss = false;
    f.immuneToPc = true;       CHECK(!StaleCombatMobEvades(f)); f.immuneToPc = false;
    f.evading = true;          CHECK(!StaleCombatMobEvades(f)); f.evading = false;
    f.inCombat = false;        CHECK(!StaleCombatMobEvades(f)); f.inCombat = true;
    f.alive = false;           CHECK(!StaleCombatMobEvades(f)); f.alive = true;
    CHECK(StaleCombatMobEvades(f));
    std::printf("PASS: %d stale-combat-mob checks\n", checks);
    return 0;
}
