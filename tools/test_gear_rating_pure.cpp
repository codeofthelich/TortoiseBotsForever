// Standalone test of forever/src/host/gear/TbGearRatingPure.h.
#include "../forever/src/host/gear/TbGearRatingPure.h"

#include <cstdio>
#include <string>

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

using namespace TortoiseBots::gear;

int main()
{
    // Norm is level + 5; a level 24 bot expects item level 29.
    CHECK(GearLevelNorm(24) == 29);
    CHECK(GearLevelNorm(60) == 65);

    // PvP slot counts as the level norm and never as below norm.
    CHECK(!GearSlotBelowNorm(45, false, true, 29));
    CHECK(!GearSlotBelowNorm(1, false, true, 29));
    CHECK(GearSlotRatedIlvl(45, false, true, 29) == 29);
    CHECK(GearSlotRatedIlvl(1, false, true, 29) == 29);
    CHECK(GearSlotBelowNorm(24, false, false, 29));
    CHECK(GearSlotRatedIlvl(24, false, false, 29) == 24);
    CHECK(GearSlotRatedIlvl(60, false, false, 29) == 29); // per slot, capped at norm

    // Reported case: a level 24 bot with a WSG trinket and 15 slots below
    // the norm (ilvl 24) is still under-geared. The WSG trinket is ilvl 45;
    // counting its raw item level would falsely lift the mean to ~88 % and
    // hide the weak slots.
    GearRatingSlot slots[17];
    for (int i = 0; i < 17; ++i)
    {
        slots[i].empty = false;
        slots[i].itemLevel = 24;
        slots[i].pvp = false;
    }
    slots[0].itemLevel = 45;
    slots[0].pvp = true; // WSG trinket
    slots[1].itemLevel = 29; // the one slot at the norm
    GearRating const rating = RateGearSlots(slots, 17, 24);
    CHECK(rating.norm == 29);
    CHECK(rating.belowNormSlots == 15);
    CHECK(rating.ratedIlvlSum == 15 * 24 + 29 + 29);
    CHECK(GearRatingUnderGeared(rating));

    // Counting the WSG trinket at its raw item level 45 would lift the mean
    // above the 85 % line (434/17 = 25.5 of norm 29); the PvP rule must keep
    // the bot under-geared.
    CHECK((15u * 24u + 45u + 29u) * 100u > 29u * 85u * 17u);
    CHECK(rating.ratedIlvlSum * 100u < 29u * 85u * 17u);

    // A bot in level-appropriate gear is not under-geared.
    GearRatingSlot good[17];
    for (int i = 0; i < 17; ++i)
    {
        good[i].empty = false;
        good[i].itemLevel = 29;
        good[i].pvp = false;
    }
    CHECK(!GearRatingUnderGeared(RateGearSlots(good, 17, 24)));

    // Empty slots count as below norm and contribute zero.
    GearRatingSlot empty[2];
    empty[0].empty = true;
    empty[1].empty = false;
    empty[1].itemLevel = 29;
    GearRating const holes = RateGearSlots(empty, 2, 24);
    CHECK(holes.emptySlots == 1);
    CHECK(holes.belowNormSlots == 1);

    // Level band labels (1-9 ... 60).
    CHECK(GearLevelBandIndex(1) == 0);
    CHECK(GearLevelBandIndex(9) == 0);
    CHECK(GearLevelBandIndex(10) == 1);
    CHECK(GearLevelBandIndex(59) == 5);
    CHECK(GearLevelBandIndex(60) == 6);
    CHECK(std::string(GearLevelBandLabel(0)) == "1-9");
    CHECK(std::string(GearLevelBandLabel(3)) == "30-39");
    CHECK(std::string(GearLevelBandLabel(6)) == "60");

    if (failed)
    {
        std::printf("%d of %d checks FAILED\n", failed, checks);
        return 1;
    }
    std::printf("gear rating pure: %d checks passed\n", checks);
    return 0;
}
