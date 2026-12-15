// Core-free talent build table and spec selection policy for ForeverCore bots.
// kBuildSteps is generated from forever/data/waterys/talent-builds.csv by forever/tools/talent_builds.py --write-header,
// which also checks every build against the class trait trees of client build 70959 (talent-trees-70959.csv).
// Pure header: no core or engine headers; unit-tested standalone by forever/tools/test_talents.cpp.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace TortoiseBots
{
namespace talents
{

struct TalentStep
{
    uint8_t classId;
    uint8_t tab;
    uint32_t talentId;
    uint8_t ranks;
    uint8_t variant;  // 0: the tab's own build; kBuildVariantTank: the tank build of a tab two roles share
};

// The druid's Feral tab is a cat build and a bear build: the feral rows are the cat's (variant 0), the bear's are variant 1
// (Wowhead Forever's dungeon and raid "Mono Bear", talent-builds.csv spec "bear"): Thick Hide where the cat takes Predatory
// Discipline, Shifting Power and a second Blood Frenzy rank.
inline constexpr uint8_t kBuildVariantTank = 1;

// The build variant a role asks for: the tank build for a feral druid whose role is tank, else the tab's own.
inline uint8_t BuildVariantFor(uint8_t classId, int tab, bool tankRole)
{
    return classId == 11 && tab == 1 && tankRole ? kBuildVariantTank : 0;
}

// A build step names a Talent.db2 ID, or for a talent without a Talent.db2 row (Forever-only talents) its TraitNode ID.
// Talent.db2 IDs stay far below this; trait node IDs start above it.
inline constexpr uint32_t kTraitNodeStepIdMin = 100000;

inline bool IsTraitNodeStepId(uint32_t id)
{
    return id >= kTraitNodeStepIdMin;
}

struct ClassWeights
{
    uint8_t classId;
    uint16_t w0;
    uint16_t w1;
    uint16_t w2;
};

inline constexpr ClassWeights kClassWeights[] = {
    {  1, 30, 30, 40 }, // Warrior: Arms, Fury, Protection
    {  2, 45, 30, 25 }, // Paladin: Holy, Protection, Retribution
    {  3, 40, 45, 15 }, // Hunter: Beast Mastery, Marksmanship, Survival
    {  4, 35, 50, 15 }, // Rogue: Assassination, Combat, Subtlety
    {  5, 30, 45, 25 }, // Priest: Discipline, Holy, Shadow
    {  7, 25, 25, 50 }, // Shaman: Elemental, Enhancement, Restoration
    {  8, 15, 35, 50 }, // Mage: Arcane, Fire, Frost
    {  9, 45, 20, 35 }, // Warlock: Affliction, Demonology, Destruction
    { 11, 20, 40, 40 }, // Druid: Balance, Feral, Restoration
};

inline constexpr TalentStep kBuildSteps[] = {
    {  1, 0,    127, 3, 0 },
    {  1, 0,    130, 3, 0 },
    {  1, 0,    131, 2, 0 },
    {  1, 0,    641, 3, 0 },
    {  1, 0,    121, 3, 0 },
    {  1, 0,    137, 1, 0 },
    {  1, 0,    136, 3, 0 },
    {  1, 0,    662, 2, 0 },
    {  1, 0,    133, 1, 0 },
    {  1, 0, 105944, 5, 0 },
    {  1, 0, 110524, 2, 0 },
    {  1, 0, 105949, 1, 0 },
    {  1, 0,    168, 2, 0 },
    {  1, 0,    135, 1, 0 },
    {  1, 0,    157, 5, 0 },
    {  1, 0,    159, 5, 0 },
    {  1, 0,    155, 5, 0 },
    {  1, 0,    160, 1, 0 },
    {  1, 0,   1542, 2, 0 },
    {  1, 0, 113636, 1, 0 },
    {  1, 1,    157, 5, 0 },
    {  1, 1,    159, 5, 0 },
    {  1, 1,    155, 5, 0 },
    {  1, 1, 105953, 3, 0 },
    {  1, 1, 113636, 1, 0 },
    {  1, 1,   1581, 5, 0 },
    {  1, 1,    165, 1, 0 },
    {  1, 1,    156, 3, 0 },
    {  1, 1, 105977, 2, 0 },
    {  1, 1,   1542, 2, 0 },
    {  1, 1,    167, 1, 0 },
    {  1, 1,    124, 3, 0 },
    {  1, 1,    127, 3, 0 },
    {  1, 1,    641, 3, 0 },
    {  1, 1,    131, 2, 0 },
    {  1, 1,    137, 1, 0 },
    {  1, 1,    121, 3, 0 },
    {  1, 1,    662, 2, 0 },
    {  1, 1,    160, 1, 0 },
    {  1, 2,   1601, 5, 0 },
    {  1, 2,    147, 3, 0 },
    {  1, 2,    128, 3, 0 },
    {  1, 2, 105971, 2, 0 },
    {  1, 2,    144, 3, 0 },
    {  1, 2,    153, 1, 0 },
    {  1, 2, 105966, 1, 0 },
    {  1, 2,    138, 2, 0 },
    {  1, 2,    152, 1, 0 },
    {  1, 2, 105961, 3, 0 },
    {  1, 2,    150, 2, 0 },
    {  1, 2,    702, 5, 0 },
    {  1, 2,    148, 1, 0 },
    {  1, 2,    157, 5, 0 },
    {  1, 2,    159, 5, 0 },
    {  1, 2,    155, 5, 0 },
    {  1, 2,    130, 4, 0 },
    {  2, 0,   1432, 5, 0 },
    {  2, 0,   1444, 3, 0 },
    {  2, 0, 110871, 2, 0 },
    {  2, 0,   1433, 1, 0 },
    {  2, 0,   1461, 5, 0 },
    {  2, 0, 105327, 1, 0 },
    {  2, 0, 105324, 2, 0 },
    {  2, 0, 110873, 1, 0 },
    {  2, 0, 105330, 1, 0 },
    {  2, 0, 105323, 1, 0 },
    {  2, 0, 113631, 2, 0 },
    {  2, 0, 110873, 1, 0 },
    {  2, 0,   1627, 5, 0 },
    {  2, 0, 105320, 1, 0 },
    {  2, 0,   1449, 5, 0 },
    {  2, 0,   1407, 5, 0 },
    {  2, 0,   1411, 3, 0 },
    {  2, 0, 105701, 3, 0 },
    {  2, 0,   1634, 2, 0 },
    {  2, 0, 105632, 2, 0 },
    {  2, 1,   1421, 5, 0 },
    {  2, 1,   1630, 3, 0 },
    {  2, 1, 105632, 2, 0 },
    {  2, 1,   1424, 2, 0 },
    {  2, 1, 105625, 1, 0 },
    {  2, 1,   1423, 3, 0 },
    {  2, 1, 110878, 1, 0 },
    {  2, 1,   1501, 3, 0 },
    {  2, 1,   1629, 5, 0 },
    {  2, 1,   1430, 1, 0 },
    {  2, 1,   1426, 5, 0 },
    {  2, 1, 110879, 3, 0 },
    {  2, 1, 110875, 1, 0 },
    {  2, 1,   1403, 5, 0 },
    {  2, 1,   1631, 2, 0 },
    {  2, 1,   1411, 3, 0 },
    {  2, 1, 105701, 3, 0 },
    {  2, 1,   1634, 2, 0 },
    {  2, 1, 105700, 1, 0 },
    {  2, 2,   1407, 5, 0 },
    {  2, 2,   1631, 2, 0 },
    {  2, 2,   1411, 3, 0 },
    {  2, 2, 105701, 3, 0 },
    {  2, 2,   1634, 2, 0 },
    {  2, 2,   1481, 1, 0 },
    {  2, 2,   1410, 3, 0 },
    {  2, 2, 105700, 1, 0 },
    {  2, 2,   1402, 3, 0 },
    {  2, 2,   1441, 1, 0 },
    {  2, 2,   1633, 1, 0 },
    {  2, 2, 110882, 5, 0 },
    {  2, 2, 105692, 1, 0 },
    {  2, 2,   1450, 5, 0 },
    {  2, 2,   1463, 5, 0 },
    {  2, 2, 105704, 2, 0 },
    {  2, 2,   1449, 5, 0 },
    {  2, 2,   1630, 3, 0 },
    {  3, 0,   1382, 5, 0 },
    {  3, 0, 104975, 2, 0 },
    {  3, 0,   1389, 1, 0 },
    {  3, 0,   1625, 2, 0 },
    {  3, 0,   1396, 5, 0 },
    {  3, 0,   1391, 1, 0 },
    {  3, 0, 104966, 1, 0 },
    {  3, 0,   1393, 5, 0 },
    {  3, 0,   1387, 1, 0 },
    {  3, 0,   1390, 2, 0 },
    {  3, 0,   1397, 5, 0 },
    {  3, 0,   1386, 1, 0 },
    {  3, 0,   1344, 5, 0 },
    {  3, 0, 105008, 1, 0 },
    {  3, 0, 110870, 3, 0 },
    {  3, 0, 105008, 4, 0 },
    {  3, 0, 105005, 2, 0 },
    {  3, 0, 105004, 1, 0 },
    {  3, 0,   1349, 4, 0 },
    {  3, 1,   1344, 5, 0 },
    {  3, 1,   1352, 3, 0 },
    {  3, 1, 105008, 5, 0 },
    {  3, 1, 105005, 2, 0 },
    {  3, 1, 110870, 3, 0 },
    {  3, 1,   1342, 5, 0 },
    {  3, 1, 105004, 1, 0 },
    {  3, 1,   1349, 5, 0 },
    {  3, 1, 105007, 1, 0 },
    {  3, 1,   1347, 3, 0 },
    {  3, 1,   1362, 5, 0 },
    {  3, 1, 104997, 1, 0 },
    {  3, 1, 104999, 2, 0 },
    {  3, 1,   1382, 5, 0 },
    {  3, 1,   1623, 5, 0 },
    {  3, 2,   1623, 5, 0 },
    {  3, 2,   1621, 2, 0 },
    {  3, 2,   1622, 3, 0 },
    {  3, 2,   1310, 3, 0 },
    {  3, 2,   1306, 2, 0 },
    {  3, 2, 110861, 5, 0 },
    {  3, 2, 104981, 1, 0 },
    {  3, 2, 104983, 2, 0 },
    {  3, 2, 104985, 2, 0 },
    {  3, 2, 110860, 2, 0 },
    {  3, 2, 110859, 4, 0 },
    {  3, 2,   1382, 5, 0 },
    {  3, 2,   1344, 5, 0 },
    {  3, 2, 105008, 5, 0 },
    {  3, 2, 110870, 3, 0 },
    {  3, 2, 105005, 2, 0 },
    {  4, 0,    270, 5, 0 },
    {  4, 0,    273, 3, 0 },
    {  4, 0,    277, 3, 0 },
    {  4, 0,    269, 2, 0 },
    {  4, 0,    382, 2, 0 },
    {  4, 0,    276, 3, 0 },
    {  4, 0, 105718, 1, 0 },
    {  4, 0,    280, 1, 0 },
    {  4, 0,    268, 5, 0 },
    {  4, 0, 105712, 1, 0 },
    {  4, 0,    682, 5, 0 },
    {  4, 0,    283, 3, 0 },
    {  4, 0,    281, 5, 0 },
    {  4, 0, 105709, 1, 0 },
    {  4, 0,    261, 1, 0 },
    {  4, 0,    186, 2, 0 },
    {  4, 0, 105719, 3, 0 },
    {  4, 0,    181, 3, 0 },
    {  4, 0,    204, 2, 0 },
    {  4, 1,    201, 2, 0 },
    {  4, 1,    276, 3, 0 },
    {  4, 1,    181, 3, 0 },
    {  4, 1,    187, 3, 0 },
    {  4, 1,    204, 2, 0 },
    {  4, 1, 105759, 2, 0 },
    {  4, 1, 108100, 1, 0 },
    {  4, 1,   1122, 3, 0 },
    {  4, 1,   1703, 2, 0 },
    {  4, 1,    223, 1, 0 },
    {  4, 1,    221, 2, 0 },
    {  4, 1,    242, 5, 0 },
    {  4, 1, 105740, 5, 0 },
    {  4, 1,    205, 1, 0 },
    {  4, 1,    270, 5, 0 },
    {  4, 1,    277, 3, 0 },
    {  4, 1,    273, 3, 0 },
    {  4, 1,    269, 2, 0 },
    {  4, 1,    382, 2, 0 },
    {  4, 1,    280, 1, 0 },
    {  4, 2,    261, 5, 0 },
    {  4, 2,    241, 3, 0 },
    {  4, 2,    244, 3, 0 },
    {  4, 2,   1123, 3, 0 },
    {  4, 2,    265, 2, 0 },
    {  4, 2,    303, 1, 0 },
    {  4, 2,    381, 1, 0 },
    {  4, 2,    245, 3, 0 },
    {  4, 2,    681, 1, 0 },
    {  4, 2,    284, 1, 0 },
    {  4, 2,    201, 2, 0 },
    {  4, 2,    247, 2, 0 },
    {  4, 2, 105757, 2, 0 },
    {  4, 2,    276, 3, 0 },
    {  4, 2,    270, 5, 0 },
    {  4, 2, 110867, 1, 0 },
    {  4, 2,    222, 2, 0 },
    {  4, 2,    273, 3, 0 },
    {  4, 2,    203, 3, 0 },
    {  4, 2, 105718, 1, 0 },
    {  4, 2,    269, 2, 0 },
    {  4, 2,    382, 2, 0 },
    {  5, 0, 105849, 5, 0 },
    {  5, 0,   1201, 5, 0 },
    {  5, 0,    347, 3, 0 },
    {  5, 0,    343, 3, 0 },
    {  5, 0,    348, 1, 0 },
    {  5, 0, 105839, 1, 0 },
    {  5, 0,    406, 3, 0 },
    {  5, 0,    341, 3, 0 },
    {  5, 0, 105834, 1, 0 },
    {  5, 0, 105835, 5, 0 },
    {  5, 0, 105840, 3, 0 },
    {  5, 0, 110855, 5, 0 },
    {  5, 0,    322, 1, 0 },
    {  5, 0,   1181, 5, 0 },
    {  5, 0,    361, 3, 0 },
    {  5, 0,    442, 1, 0 },
    {  5, 0,    408, 3, 0 },
    {  5, 1,    406, 3, 0 },
    {  5, 1, 110855, 5, 0 },
    {  5, 1,   1181, 5, 0 },
    {  5, 1,    442, 1, 0 },
    {  5, 1,    361, 3, 0 },
    {  5, 1,    408, 3, 0 },
    {  5, 1, 105856, 1, 0 },
    {  5, 1,    402, 5, 0 },
    {  5, 1, 105849, 5, 0 },
    {  5, 1,    404, 3, 0 },
    {  5, 1,   1561, 1, 0 },
    {  5, 1, 105855, 2, 0 },
    {  5, 1, 105851, 1, 0 },
    {  5, 1,   1201, 5, 0 },
    {  5, 1,    347, 3, 0 },
    {  5, 1,    348, 1, 0 },
    {  5, 1,    343, 3, 0 },
    {  5, 1,    341, 1, 0 },
    {  5, 2,    465, 5, 0 },
    {  5, 2,    482, 2, 0 },
    {  5, 2,    463, 5, 0 },
    {  5, 2,    501, 1, 0 },
    {  5, 2, 105825, 2, 0 },
    {  5, 2,    881, 2, 0 },
    {  5, 2,    481, 3, 0 },
    {  5, 2,    484, 1, 0 },
    {  5, 2,    461, 3, 0 },
    {  5, 2, 105819, 2, 0 },
    {  5, 2, 105823, 5, 0 },
    {  5, 2,    462, 5, 0 },
    {  5, 2,    521, 1, 0 },
    {  5, 2,    541, 1, 0 },
    {  5, 2, 105849, 5, 0 },
    {  5, 2,   1201, 5, 0 },
    {  5, 2,    347, 3, 0 },
    {  8, 0,     80, 5, 0 },
    {  8, 0, 105809, 2, 0 },
    {  8, 0,     75, 5, 0 },
    {  8, 0, 105806, 1, 0 },
    {  8, 0,     74, 2, 0 },
    {  8, 0, 113627, 1, 0 },
    {  8, 0,   1142, 3, 0 },
    {  8, 0,     81, 3, 0 },
    {  8, 0,     77, 5, 0 },
    {  8, 0,     86, 1, 0 },
    {  8, 0,   1649, 3, 0 },
    {  8, 0,    421, 3, 0 },
    {  8, 0,     87, 1, 0 },
    {  8, 0,   1141, 5, 0 },
    {  8, 0,     26, 2, 0 },
    {  8, 0,     34, 5, 0 },
    {  8, 0,     27, 2, 0 },
    {  8, 0,     29, 1, 0 },
    {  8, 0, 105786, 1, 0 },
    {  8, 1,     26, 5, 0 },
    {  8, 1,   1141, 5, 0 },
    {  8, 1,     34, 5, 0 },
    {  8, 1,     29, 1, 0 },
    {  8, 1, 105786, 1, 0 },
    {  8, 1,     27, 2, 0 },
    {  8, 1,   1639, 3, 0 },
    {  8, 1,     33, 3, 0 },
    {  8, 1,     25, 3, 0 },
    {  8, 1,     35, 3, 0 },
    {  8, 1,   1649, 3, 0 },
    {  8, 1,     36, 1, 0 },
    {  8, 1,     80, 5, 0 },
    {  8, 1,     75, 5, 0 },
    {  8, 1,     74, 2, 0 },
    {  8, 1, 105809, 2, 0 },
    {  8, 1, 105806, 1, 0 },
    {  8, 1,     32, 1, 0 },
    {  8, 2,     37, 5, 0 },
    {  8, 2,   1649, 3, 0 },
    {  8, 2,     73, 5, 0 },
    {  8, 2, 105767, 1, 0 },
    {  8, 2,     38, 3, 0 },
    {  8, 2,     67, 3, 0 },
    {  8, 2, 105764, 2, 0 },
    {  8, 2,     72, 1, 0 },
    {  8, 2,     66, 3, 0 },
    {  8, 2,     63, 3, 0 },
    {  8, 2,     69, 1, 0 },
    {  8, 2,     71, 1, 0 },
    {  8, 2,     68, 5, 0 },
    {  8, 2,     64, 3, 0 },
    {  8, 2,    741, 2, 0 },
    {  8, 2,     85, 3, 0 },
    {  8, 2,     78, 2, 0 },
    {  8, 2,     75, 5, 0 },
    {  7, 0,    563, 5, 0 },
    {  7, 0,    564, 5, 0 },
    {  7, 0,    721, 3, 0 },
    {  7, 0,    561, 3, 0 },
    {  7, 0,    574, 1, 0 },
    {  7, 0,   1642, 3, 0 },
    {  7, 0, 104759, 3, 0 },
    {  7, 0,    562, 1, 0 },
    {  7, 0,    567, 2, 0 },
    {  7, 0,    565, 5, 0 },
    {  7, 0,    593, 5, 0 },
    {  7, 0,    573, 1, 0 },
    {  7, 0, 104734, 3, 0 },
    {  7, 0,    613, 5, 0 },
    {  7, 0,    595, 2, 0 },
    {  7, 0, 104732, 1, 0 },
    {  7, 0,    614, 3, 0 },
    {  7, 1,    613, 5, 0 },
    {  7, 1, 104755, 3, 0 },
    {  7, 1,    614, 3, 0 },
    {  7, 1, 104749, 1, 0 },
    {  7, 1,    611, 3, 0 },
    {  7, 1,    901, 1, 0 },
    {  7, 1,    605, 2, 0 },
    {  7, 1,    602, 5, 0 },
    {  7, 1, 104742, 2, 0 },
    {  7, 1,    616, 1, 0 },
    {  7, 1, 104744, 2, 0 },
    {  7, 1, 104741, 5, 0 },
    {  7, 1,    593, 5, 0 },
    {  7, 1, 104740, 1, 0 },
    {  7, 1,    563, 5, 0 },
    {  7, 1,   1645, 3, 0 },
    {  7, 1,    561, 3, 0 },
    {  7, 1,    574, 1, 0 },
    {  7, 2,    593, 5, 0 },
    {  7, 2, 104734, 3, 0 },
    {  7, 2,    586, 5, 0 },
    {  7, 2, 104732, 1, 0 },
    {  7, 2,    587, 3, 0 },
    {  7, 2,    590, 1, 0 },
    {  7, 2,    581, 3, 0 },
    {  7, 2,   1648, 3, 0 },
    {  7, 2,    594, 5, 0 },
    {  7, 2,    591, 1, 0 },
    {  7, 2,    592, 5, 0 },
    {  7, 2, 104724, 1, 0 },
    {  7, 2,    588, 5, 0 },
    {  7, 2,    614, 5, 0 },
    {  7, 2,    613, 5, 0 },
    {  9, 0,   1003, 5, 0 },
    {  9, 0,   1005, 5, 0 },
    {  9, 0,   1284, 2, 0 },
    {  9, 0, 105917, 3, 0 },
    {  9, 0,   1002, 2, 0 },
    {  9, 0, 110876, 5, 0 },
    {  9, 0,   1041, 1, 0 },
    {  9, 0,   1004, 3, 0 },
    {  9, 0,   1042, 5, 0 },
    {  9, 0, 105909, 1, 0 },
    {  9, 0,   1007, 2, 0 },
    {  9, 0,   1061, 1, 0 },
    {  9, 0,   1223, 5, 0 },
    {  9, 0,   1242, 3, 0 },
    {  9, 0, 105902, 2, 0 },
    {  9, 0,   1281, 1, 0 },
    {  9, 0,    944, 5, 0 },
    {  9, 1,   1262, 5, 0 },
    {  9, 1, 105899, 2, 0 },
    {  9, 1,   1242, 3, 0 },
    {  9, 1,   1227, 2, 0 },
    {  9, 1,   1281, 1, 0 },
    {  9, 1,   1243, 3, 0 },
    {  9, 1, 105896, 3, 0 },
    {  9, 1,   1226, 1, 0 },
    {  9, 1,   1282, 1, 0 },
    {  9, 1, 105893, 3, 0 },
    {  9, 1,   1223, 1, 0 },
    {  9, 1,   1244, 5, 0 },
    {  9, 1,   1003, 5, 0 },
    {  9, 1, 105890, 1, 0 },
    {  9, 1,   1005, 5, 0 },
    {  9, 1, 105897, 2, 0 },
    {  9, 1,    943, 5, 0 },
    {  9, 1,   1222, 3, 0 },
    {  9, 2,    943, 5, 0 },
    {  9, 2,    982, 5, 0 },
    {  9, 2,    941, 3, 0 },
    {  9, 2,    963, 1, 0 },
    {  9, 2,    967, 5, 0 },
    {  9, 2, 105880, 1, 0 },
    {  9, 2,    965, 3, 0 },
    {  9, 2, 105877, 3, 0 },
    {  9, 2, 105876, 1, 0 },
    {  9, 2, 105875, 5, 0 },
    {  9, 2, 105874, 1, 0 },
    {  9, 2,   1005, 5, 0 },
    {  9, 2,   1223, 5, 0 },
    {  9, 2,   1007, 2, 0 },
    {  9, 2,   1242, 3, 0 },
    {  9, 2, 105902, 2, 0 },
    {  9, 2,   1281, 1, 0 },
    { 11, 0,    762, 5, 0 },
    { 11, 0, 104924, 2, 0 },
    { 11, 0,    783, 3, 0 },
    { 11, 0, 104927, 2, 0 },
    { 11, 0,    763, 2, 0 },
    { 11, 0,    764, 2, 0 },
    { 11, 0, 104928, 1, 0 },
    { 11, 0,    827, 1, 0 },
    { 11, 0,    792, 5, 0 },
    { 11, 0,    789, 1, 0 },
    { 11, 0, 104935, 3, 0 },
    { 11, 0,    790, 5, 0 },
    { 11, 0,    793, 1, 0 },
    { 11, 0,    784, 5, 0 },
    { 11, 0,    823, 5, 0 },
    { 11, 0,    829, 3, 0 },
    { 11, 0,    824, 5, 0 },
    { 11, 1,    796, 5, 0 },
    { 11, 1,    807, 2, 0 },
    { 11, 1,    799, 3, 0 },
    { 11, 1,    805, 2, 0 },
    { 11, 1, 104944, 1, 0 },
    { 11, 1,    798, 2, 0 },
    { 11, 1,    803, 3, 0 },
    { 11, 1,    801, 2, 0 },
    { 11, 1,    809, 1, 0 },
    { 11, 1, 104951, 1, 0 },
    { 11, 1, 104950, 2, 0 },
    { 11, 1, 104949, 1, 0 },
    { 11, 1, 104953, 5, 0 },
    { 11, 1, 113563, 1, 0 },
    { 11, 1,    808, 5, 0 },
    { 11, 1, 104956, 1, 0 },
    { 11, 1, 104924, 5, 0 },
    { 11, 1,    824, 5, 0 },
    { 11, 1,    764, 2, 0 },
    { 11, 1, 104927, 2, 0 },
    { 11, 1,    796, 5, 1 },
    { 11, 1,    807, 2, 1 },
    { 11, 1,    794, 3, 1 },
    { 11, 1, 104944, 1, 1 },
    { 11, 1,    805, 2, 1 },
    { 11, 1,    798, 2, 1 },
    { 11, 1, 104949, 1, 1 },
    { 11, 1,    803, 3, 1 },
    { 11, 1,    799, 3, 1 },
    { 11, 1,    809, 1, 1 },
    { 11, 1, 104950, 2, 1 },
    { 11, 1,    801, 1, 1 },
    { 11, 1, 104953, 5, 1 },
    { 11, 1, 104956, 1, 1 },
    { 11, 1,    808, 5, 1 },
    { 11, 1,    824, 5, 1 },
    { 11, 1, 104924, 5, 1 },
    { 11, 1,    764, 2, 1 },
    { 11, 1, 104927, 2, 1 },
    { 11, 2,    808, 5, 0 },
    { 11, 2,    829, 3, 0 },
    { 11, 2,    824, 5, 0 },
    { 11, 2, 104918, 1, 0 },
    { 11, 2,    823, 5, 0 },
    { 11, 2,    828, 5, 0 },
    { 11, 2,    844, 1, 0 },
    { 11, 2,    830, 3, 0 },
    { 11, 2, 104911, 3, 0 },
    { 11, 2,    831, 1, 0 },
    { 11, 2, 104924, 5, 0 },
    { 11, 2,    825, 5, 0 },
    { 11, 2, 104910, 1, 0 },
    { 11, 2, 104927, 2, 0 },
    { 11, 2,    783, 3, 0 },
    { 11, 2, 104928, 1, 0 },
    { 11, 2,    764, 2, 0 },
};

inline char const* SpecName(uint8_t classId, int tab)
{
    if (tab < 0 || tab > 2)
        return "none";
    switch (classId)
    {
        case 1:  return tab == 0 ? "arms" : (tab == 1 ? "fury" : "protection");
        case 2:  return tab == 0 ? "holy" : (tab == 1 ? "protection" : "retribution");
        case 3:  return tab == 0 ? "beastmastery" : (tab == 1 ? "marksmanship" : "survival");
        case 4:  return tab == 0 ? "assassination" : (tab == 1 ? "combat" : "subtlety");
        case 5:  return tab == 0 ? "discipline" : (tab == 1 ? "holy" : "shadow");
        case 7:  return tab == 0 ? "elemental" : (tab == 1 ? "enhancement" : "restoration");
        case 8:  return tab == 0 ? "arcane" : (tab == 1 ? "fire" : "frost");
        case 9:  return tab == 0 ? "affliction" : (tab == 1 ? "demonology" : "destruction");
        case 11: return tab == 0 ? "balance" : (tab == 1 ? "feral" : "restoration");
        default: return "unknown";
    }
}

// The pool's spec roll with the live server's weights (TortoiseBots.Pool.CensusSpec): the share of each spec among
// a class's level 60 characters, per mille, copied from forever/data/aotc/spec-population.csv (aotc.gg, read 2026-11-24).
// Tab order is the class's own (SpecName): the same tabs kClassWeights above comment.
inline constexpr ClassWeights kCensusSpecWeights[] = {
    {  1, 100, 310, 580 }, // Warrior: Arms, Fury, Protection
    {  2, 100, 400, 500 }, // Paladin: Holy, Protection, Retribution
    {  3, 610, 260, 130 }, // Hunter: Beast Mastery, Marksmanship, Survival
    {  4,  90, 720, 190 }, // Rogue: Assassination, Combat, Subtlety
    {  5, 160, 250, 590 }, // Priest: Discipline, Holy, Shadow
    {  7, 120, 690, 190 }, // Shaman: Elemental, Enhancement, Restoration
    {  8, 350,  40, 610 }, // Mage: Arcane, Fire, Frost
    {  9, 600, 350,  50 }, // Warlock: Affliction, Demonology, Destruction
    { 11, 160, 630, 220 }, // Druid: Balance, Feral, Restoration
};

// The tree a bot's own lasting role spends in (PlayerbotAIStorage lasting role: 1 tank, 2 healer), -1 for a role with no one tree
// of its own (damage, none, a shaman tank): a warrior tank Protection, a paladin tank Protection and healer Holy, a druid tank
// Feral (the bear build) and healer Restoration, a priest healer Holy, a shaman healer Restoration.
inline int RoleTreeTab(uint8_t classId, uint8_t lastingRole)
{
    if (lastingRole == 1)
        return classId == 1 ? 2 : (classId == 2 ? 1 : (classId == 11 ? 1 : -1));
    if (lastingRole == 2)
        return classId == 2 ? 0 : (classId == 5 ? 1 : (classId == 7 ? 2 : (classId == 11 ? 2 : -1)));
    return -1;
}

// The tab a spend is forced into. A forced spec tab (the owner's spec) always; else a role hire's starting tree
// (`.bot hire paladin tank`) for as long as none of the bot's points sit in it; else none (PickSpecTabForBot reads the points, then
// the guid). Every build in kBuildSteps puts its first point in its own tree and keeps that tree ahead at every point to 51, so
// from the first point on the points alone keep the hire in its role's tree, whichever sync spends first.
inline int SpendForcedTab(int forcedSpecTab, int roleTreeTab, int tab0Spent, int tab1Spent, int tab2Spent)
{
    if (forcedSpecTab >= 0 && forcedSpecTab <= 2)
        return forcedSpecTab;
    if (roleTreeTab < 0 || roleTreeTab > 2)
        return -1;
    int const counts[3] = { tab0Spent, tab1Spent, tab2Spent };
    return counts[roleTreeTab] > 0 ? -1 : roleTreeTab;
}

// The role tree has done its job once a point sits in it, and is moot once a spec is forced: the sync forgets it then.
inline bool RoleTreeDone(int forcedSpecTab, int roleTreeTab, int tab0Spent, int tab1Spent, int tab2Spent)
{
    if (roleTreeTab < 0 || roleTreeTab > 2 || (forcedSpecTab >= 0 && forcedSpecTab <= 2))
        return true;
    int const counts[3] = { tab0Spent, tab1Spent, tab2Spent };
    return counts[roleTreeTab] > 0;
}

// Order of the two role mechanisms: a fresh role hire's starting tree (SpendForcedTab, from TbHireProvision) arrives here as
// `forcedSpecTab` and wins for the first spend, even over a respec; once RoleTreeDone clears it, `roleTab` (the lasting role,
// RoleTreeTab) steers the later spends and respecs.
// The tab a bot spends in: its forced tab (a spec word, a hire's spec, a role hire's starting tree) first; then the tab its points are in, so a bot keeps the spec
// it plays; then its own role's tree (`roleTab`, RoleTreeTab); then a roll from its guid. A respec (`respec`) has no points to
// keep, so there the role's tree comes before the points it had: a role order followed by `.bot talents reset` takes the role's tree.
inline int PickSpecTabForBot(uint8_t classId, uint32_t guidLow, int forcedSpecTab, int tab0Spent, int tab1Spent, int tab2Spent,
    bool censusWeights = false, int roleTab = -1, bool respec = false)
{
    if (forcedSpecTab >= 0 && forcedSpecTab <= 2)
        return forcedSpecTab;
    bool const hasRoleTab = roleTab >= 0 && roleTab <= 2;
    if (respec && hasRoleTab)
        return roleTab;

    if (tab0Spent + tab1Spent + tab2Spent > 0)
    {
        int const counts[3] = { tab0Spent, tab1Spent, tab2Spent };
        int best = 0;
        for (int i = 1; i < 3; ++i)
            if (counts[i] > counts[best])
                best = i;
        return best;
    }
    if (hasRoleTab)
        return roleTab;

    uint32_t h = guidLow * 0x9E3779B1u;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;

    for (ClassWeights const& cw : censusWeights ? kCensusSpecWeights : kClassWeights)
    {
        if (cw.classId != classId)
            continue;
        uint32_t const total = uint32_t(cw.w0) + cw.w1 + cw.w2;
        if (!total)
            return 0;
        uint32_t const roll = h % total;
        if (roll < cw.w0)
            return 0;
        if (roll < uint32_t(cw.w0) + cw.w1)
            return 1;
        return 2;
    }
    return 0;
}

// The census's share of one spec tab among its class's level 60 characters, per mille (0 for a class outside the table).
inline uint16_t CensusSpecSharePm(uint8_t classId, int tab)
{
    if (tab < 0 || tab > 2)
        return 0;
    for (ClassWeights const& cw : kCensusSpecWeights)
    {
        if (cw.classId != classId)
            continue;
        return tab == 0 ? cw.w0 : (tab == 1 ? cw.w1 : cw.w2);
    }
    return 0;
}

inline bool TalentMatchesClass(int8_t talentClassId, uint8_t targetClassId)
{
    // Classic 1.60.1 Talent.db2 leaves ClassID=0 and scopes via TabID; accept 0 or exact match.
    return talentClassId == 0 || talentClassId == int8_t(targetClassId);
}

inline size_t BuildStepCount(uint8_t classId, int tab, uint8_t variant = 0)
{
    size_t n = 0;
    for (TalentStep const& s : kBuildSteps)
        if (s.classId == classId && int(s.tab) == tab && s.variant == variant)
            ++n;
    return n;
}

// A variant the table has no rows for falls back to the tab's own build.
inline std::vector<uint32_t> PlanNextSteps(uint8_t classId, int tab, std::unordered_map<uint32_t, uint8_t> const& currentRanks,
    uint8_t variant = 0)
{
    std::vector<uint32_t> out;
    if (tab < 0 || tab > 2)
        return out;
    if (variant && !BuildStepCount(classId, tab, variant))
        variant = 0;

    std::unordered_map<uint32_t, uint8_t> current = currentRanks;
    std::unordered_map<uint32_t, uint8_t> cumulative;
    for (TalentStep const& step : kBuildSteps)
    {
        if (step.classId != classId || int(step.tab) != tab || step.variant != variant)
            continue;
        uint8_t& target = cumulative[step.talentId];
        target = uint8_t(target + step.ranks);
        uint8_t& cur = current[step.talentId];
        while (cur < target)
        {
            out.push_back(step.talentId);
            ++cur;
        }
    }
    return out;
}

// The build of a two-build tab a bot spends its points on. The points already spent decide first, as they decide the tab
// (PickSpecTabForBot): a rank one build takes and the other does not (Thick Hide for the bear; Predatory Discipline,
// Shifting Power or a second Blood Frenzy rank for the cat) keeps the bot on that build, so a role change never adds a
// second build's talents on top of the first; the other build needs a reset. Ranks both builds take decide nothing. Only
// with no such rank (a fresh bot, a reset, a low level spent only on the shared talents), or as many on each side, the
// bot's own lasting role picks: `lastingTankRole` is the role it was hired with or ordered to (`.bot role`, `.tb role`),
// never a role a dungeon run, the dungeon finder or a group fill holds for a while.
inline uint8_t PickBuildVariant(uint8_t classId, int tab, bool lastingTankRole,
    std::unordered_map<uint32_t, uint8_t> const& currentRanks)
{
    if (tab < 0 || tab > 2 || !BuildStepCount(classId, tab, kBuildVariantTank))
        return 0;
    std::unordered_map<uint32_t, uint32_t> own, tank;
    for (TalentStep const& step : kBuildSteps)
    {
        if (step.classId != classId || int(step.tab) != tab)
            continue;
        (step.variant == kBuildVariantTank ? tank : own)[step.talentId] += step.ranks;
    }
    auto target = [](std::unordered_map<uint32_t, uint32_t> const& build, uint32_t id) -> uint32_t
    {
        auto it = build.find(id);
        return it == build.end() ? 0 : it->second;
    };
    uint32_t ownOnly = 0, tankOnly = 0;
    auto weigh = [&](uint32_t id)
    {
        auto it = currentRanks.find(id);
        if (it == currentRanks.end())
            return;
        uint32_t const held = it->second, o = target(own, id), t = target(tank, id);
        ownOnly += std::min(held, o) > t ? std::min(held, o) - t : 0;
        tankOnly += std::min(held, t) > o ? std::min(held, t) - o : 0;
    };
    // Every talent either build names, once (a rank is keyed by both its Talent.db2 id and its node id in currentRanks, a
    // step by one of them).
    for (auto const& [id, ranks] : own)
        weigh(id);
    for (auto const& [id, ranks] : tank)
        if (own.find(id) == own.end())
            weigh(id);
    if (tankOnly != ownOnly)
        return tankOnly > ownOnly ? kBuildVariantTank : 0;
    return BuildVariantFor(classId, tab, lastingTankRole);
}

// The build a respec (`.bot talents reset`) re-spends: the bot's own lasting role picks when it has one (a role order followed by a
// reset is how a cat becomes a bear, or a bear a cat); without one (a restart empties the role store) the points it had before the
// reset pick, so a respec never turns a bear into a cat or a cat into a bear on its own.
inline uint8_t PickBuildVariantForRespec(uint8_t classId, int tab, uint8_t lastingRole,
    std::unordered_map<uint32_t, uint8_t> const& ranksBeforeReset)
{
    if (lastingRole)
        return PickBuildVariant(classId, tab, lastingRole == 1, {});
    return PickBuildVariant(classId, tab, false, ranksBeforeReset);
}

// A respec keeps only the class-granted ranks. A spent entry has to leave the config list, not stay at rank 0:
// TraitMgr::ValidateConfig checks every entry against its row's spent-points gate and its parent edges whether its rank
// is 0 or not, so a list of rank-0 entries rejects every candidate build. The core's own commit handler erases an entry
// committed at rank 0 for the same reason.
inline bool RespecKeepsEntry(int32_t grantedRanks)
{
    return grantedRanks > 0;
}

// A spec word (`.tb spec`, `.bot role <spec>`) re-spends the talents into its tree (#927): when the spec changed, or when a
// spent point sits outside the word's tree (a Fury warrior told `protection` keeps its Fury points otherwise). A bare role
// (no tab, -1) or no word written (-2) never respecs. Counts are the bot's spent points per tab (0-2).
inline bool SpecWordRespecs(int wantedTab, bool specChanged, int32_t tab0Spent, int32_t tab1Spent, int32_t tab2Spent)
{
    if (wantedTab < 0 || wantedTab > 2)
        return false;
    if (specChanged)
        return true;
    int32_t const counts[3] = { tab0Spent, tab1Spent, tab2Spent };
    for (int tab = 0; tab < 3; ++tab)
        if (tab != wantedTab && counts[tab] > 0)
            return true;
    return false;
}

struct FallbackNode
{
    int32_t traitNodeId = 0;
    int32_t traitNodeEntryId = 0;
    int32_t maxRanks = 0;
    int32_t posX = 0;
    int32_t posY = 0;
    int tab = -1;
};

// Orders valid talent nodes for fallback spending: mainTab first, then remaining tabs (0..2),
// and within each tab by row (posY ascending, top to bottom), then left-to-right (posX ascending).
inline std::vector<FallbackNode> OrderFallbackNodes(std::vector<FallbackNode> nodes, int mainTab)
{
    nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [](FallbackNode const& n)
    {
        return n.tab < 0 || n.tab > 2 || n.maxRanks <= 0 || n.traitNodeId <= 0 || n.traitNodeEntryId <= 0;
    }), nodes.end());

    auto tabRank = [mainTab](int tab) -> int
    {
        return tab == mainTab ? 0 : (1 + tab);
    };

    std::sort(nodes.begin(), nodes.end(), [&](FallbackNode const& a, FallbackNode const& b)
    {
        int const ta = tabRank(a.tab);
        int const tb = tabRank(b.tab);
        if (ta != tb)
            return ta < tb;
        if (a.posY != b.posY)
            return a.posY < b.posY;
        if (a.posX != b.posX)
            return a.posX < b.posX;
        if (a.traitNodeId != b.traitNodeId)
            return a.traitNodeId < b.traitNodeId;
        return a.traitNodeEntryId < b.traitNodeEntryId;
    });
    return nodes;
}

} // namespace talents
} // namespace TortoiseBots
