// Standalone test of ai/playerbot/policy/gear/VendorGearUpgradePolicy.h.
#include "../ai/playerbot/policy/gear/VendorGearUpgradePolicy.h"

#include <cstdio>

namespace
{
int checks = 0;
int failed = 0;

void Check(bool ok, char const* what, int line)
{
    ++checks;
    if (ok)
        return;
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
}
}

#define CHECK(cond) Check((cond), #cond, __LINE__)

int main()
{
    using namespace ai;

    CHECK(IsVendorGearUpgradeCandidate(2, 7));   // sword
    CHECK(IsVendorGearUpgradeCandidate(2, 4));   // mace
    CHECK(IsVendorGearUpgradeCandidate(4, 1));   // cloth armour
    CHECK(IsVendorGearUpgradeCandidate(4, 6));   // shield
    CHECK(!IsVendorGearUpgradeCandidate(2, 14)); // profession tool
    CHECK(!IsVendorGearUpgradeCandidate(2, 16)); // thrown ammo
    CHECK(IsVendorGearUpgradeCandidate(4, 0));   // misc armour: rings, trinkets, cloaks
    CHECK(!IsVendorGearUpgradeCandidate(0, 0));

    // Empty slots always want an upgrade; grey/white clearly below level too.
    CHECK(VendorGearSlotWantsUpgrade(false, 0, 0, 15));
    CHECK(VendorGearSlotWantsUpgrade(true, 1, 1, 7));
    CHECK(!VendorGearSlotWantsUpgrade(true, 1, 1, 6));
    CHECK(VendorGearSlotWantsUpgrade(true, 0, 9, 15));
    CHECK(!VendorGearSlotWantsUpgrade(true, 1, 12, 15));
    CHECK(!VendorGearSlotWantsUpgrade(true, 2, 5, 20)); // green untouched
    CHECK(!VendorGearSlotWantsUpgrade(true, 3, 10, 40));

    // Level cap follows bot level + above, bounded by the global ceiling.
    CHECK(VendorGearItemLevelCap(25, 5, 100) == 30);
    CHECK(VendorGearItemLevelAllowed(30, 25, 5, 100));
    CHECK(!VendorGearItemLevelAllowed(31, 25, 5, 100));
    CHECK(VendorGearItemLevelCap(25, 5, 28) == 28);
    CHECK(!VendorGearItemLevelAllowed(29, 25, 5, 28));
    CHECK(VendorGearItemLevelCap(60, 5, 0) == 65);

    // Both the purse and the "free money for gear" budget must cover the price.
    CHECK(VendorGearUpgradeAffordable(100, 500, 200));
    CHECK(!VendorGearUpgradeAffordable(100, 50, 200));
    CHECK(!VendorGearUpgradeAffordable(100, 500, 50));

    if (failed)
    {
        std::printf("%d of %d checks FAILED\n", failed, checks);
        return 1;
    }
    std::printf("vendor gear upgrade policy: %d checks passed\n", checks);
    return 0;
}
