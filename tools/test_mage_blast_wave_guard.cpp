// Standalone test for the guard inputs Blast Wave's action reads:
// CastBlastWaveAction asks CcGuard::AreaSpellBlocked about the mage's own
// 10-yard burst, and that verdict is "a `.tb ignore` mob near the burst, an
// enemy under damage-breakable crowd control in it, or a protected
// crowd-control mark in it". Each rule is a core-free policy; this drives the
// three with the burst's geometry, so a sheep or sap nearby holds the cast, an
// ignored or pending-CC mob nearby holds it too, and a clear area lets it
// through.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_mage_blast_wave_guard.cpp -o /tmp/test_mage_blast_wave_guard
//   /tmp/test_mage_blast_wave_guard

#include "../ai/playerbot/policy/combat/CcAreaGuardPolicy.h"
#include "../ai/playerbot/policy/combat/IgnoreMobPolicy.h"
#include "../ai/playerbot/strategy/values/CcMarkHoldPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <list>

namespace
{
constexpr float kBlastWaveRadiusYd = 10.0f; // the action's own burst radius

int g_failed = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_failed; } } while (0)

// The shared breakable-CC scan, driven with a unit at `x` yards east.
struct Unit
{
    float x = 0.0f;
    bool alive = true;
    bool breakableCc = false;
};

bool BreakableCcInBurst(Unit const* unit, float radius, std::uint32_t mapId = 1)
{
    std::list<std::uint64_t> possible;
    if (unit)
        possible.push_back(1);
    return ai::AnyBreakableCcInArea(possible,
        [unit](std::uint64_t) { return unit; },
        [](Unit const* u) { return u->alive; },
        [](Unit const* u, std::uint32_t map) { return map == 1 && u; },
        [](Unit const* u, float px, float, float, float radius)
        { return ai::CcAreaCylinderContains(std::fabs(u->x - px), 0.0f, radius); },
        [](Unit const* u) { return u->breakableCc; },
        mapId, 0.0f, 0.0f, 0.0f, radius);
}
} // namespace

int main()
{
    // An ignored mob inside the burst holds the cast; away from it, it does not.
    CHECK(ai::AoEBlockedByIgnored(kBlastWaveRadiusYd, 6.0f, 6.0f));
    CHECK(!ai::AoEBlockedByIgnored(kBlastWaveRadiusYd, 40.0f, 45.0f));

    // A pending-CC mark (a held crowd-control mark in the blast) holds it.
    CHECK(ai::CcAreaSpellBlocked(false, true, false, false));
    // The bot's own mark it will sheep next holds it too, while other enemies
    // are left; once only marks are left the party kills them and the burst goes.
    CHECK(ai::CcAreaSpellBlocked(false, false, true, false));
    CHECK(!ai::CcAreaSpellBlocked(false, false, true, true));

    // A sheeped mob in the burst holds it; the same mob outside does not.
    Unit const sheep{ 6.0f, true, true };
    CHECK(BreakableCcInBurst(&sheep, kBlastWaveRadiusYd));
    CHECK(!BreakableCcInBurst(&sheep, 4.0f));

    // Clear area: none of the three rules fires.
    CHECK(!ai::AoEBlockedByIgnored(kBlastWaveRadiusYd, 40.0f, 45.0f));
    CHECK(!ai::CcAreaSpellBlocked(false, false, false, false));
    CHECK(!BreakableCcInBurst(nullptr, kBlastWaveRadiusYd));
    Unit const stunned{ 3.0f, true, false };
    CHECK(!BreakableCcInBurst(&stunned, kBlastWaveRadiusYd));

    // The opening pull (reported): the mage's assigned Moon mark stands inside
    // the burst awaiting Polymorph while another enemy fights. The mark is not
    // fighting yet, so it is in no attackers list; the guard must still hold
    // the burst - the unpulled mark is held, and it is also the mage's own
    // mark it will CC while other enemies are left.
    ai::CcMarkHoldState prePull;
    prePull.inCombat = false;
    CHECK(ai::CcMarkHeld(prePull));
    CHECK(ai::CcAreaSpellBlocked(false, ai::CcMarkHeld(prePull), true, false));

    if (g_failed)
    {
        std::fprintf(stderr, "%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("test_mage_blast_wave_guard: all checks passed\n");
    return 0;
}
