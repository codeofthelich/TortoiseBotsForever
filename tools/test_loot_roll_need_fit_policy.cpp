// Standalone test of ai/playerbot/policy/loot/LootRollNeedFitPolicy.h.
#include "../ai/playerbot/policy/loot/LootRollNeedFitPolicy.h"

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

    // The reported case: a druid healer must not NEED a strength two-hander
    // made for warriors.
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Strength, ItemStatFamily::Spell,
        SPEC_PRIORITY_CLASS_DRUID));
    // A healer/caster still NEEDs spell gear.
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Spell, ItemStatFamily::Spell,
        SPEC_PRIORITY_CLASS_DRUID));
    // A healer never NEEDs agility or tank gear either.
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Agility, ItemStatFamily::Spell,
        SPEC_PRIORITY_CLASS_PRIEST));
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Tank, ItemStatFamily::Spell,
        SPEC_PRIORITY_CLASS_SHAMAN));

    // Physical and tank specs take physical gear, never caster gear.
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Strength, ItemStatFamily::Strength,
        SPEC_PRIORITY_CLASS_WARRIOR));
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Tank, ItemStatFamily::Tank,
        SPEC_PRIORITY_CLASS_WARRIOR));
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Strength, ItemStatFamily::Tank,
        SPEC_PRIORITY_CLASS_WARRIOR));
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Spell, ItemStatFamily::Strength,
        SPEC_PRIORITY_CLASS_WARRIOR));
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Spell, ItemStatFamily::Tank,
        SPEC_PRIORITY_CLASS_PALADIN));

    // Class stat coverage still applies: a hunter does not need strength gear.
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Agility, ItemStatFamily::Agility,
        SPEC_PRIORITY_CLASS_HUNTER));
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Strength, ItemStatFamily::Agility,
        SPEC_PRIORITY_CLASS_HUNTER));
    CHECK(!LootRollNeedFitsRole(ItemStatFamily::Strength, ItemStatFamily::Agility,
        SPEC_PRIORITY_CLASS_ROGUE));

    // Feral dps is a strength spec but may use agility leather.
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Agility, ItemStatFamily::Strength,
        SPEC_PRIORITY_CLASS_DRUID));

    // Items without a clear primary stat fall back to the other gates.
    CHECK(LootRollNeedFitsRole(ItemStatFamily::None, ItemStatFamily::Spell,
        SPEC_PRIORITY_CLASS_DRUID));
    CHECK(LootRollNeedFitsRole(ItemStatFamily::Strength, ItemStatFamily::None,
        SPEC_PRIORITY_CLASS_WARRIOR));

    if (failed)
    {
        std::printf("%d of %d checks FAILED\n", failed, checks);
        return 1;
    }
    std::printf("loot roll need fit policy: %d checks passed\n", checks);
    return 0;
}
