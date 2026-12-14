// Standalone regression test for the shared field kit (runtime/policy/fieldkit/FieldKitPolicy.h):
// the per-class reagent brackets, the level potion ladder, First Aid bandages, the rogue/warrior thrown ladder,
// the class-consumable lines `.bot maintenance` stocks, the named combat items, the bounded stack targets and the
// fact that a fresh hire of every reagent-using class plans a full kit. Ids and stack sizes were checked against
// ForeverCore's ItemSparse.db2.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra -pedantic -I. tools/test_field_kit_policy.cpp -o /tmp/test_field_kit
//   /tmp/test_field_kit

#include "runtime/policy/fieldkit/FieldKitPolicy.h"
#include "forever/src/host/TbAutoFoodPure.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace TortoiseBots;
using namespace TortoiseBots::fieldkit;

namespace
{

int checks = 0;

#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

// ItemSparse.db2 maximum stacks for every id this test plans.
struct StackRow
{
    std::uint32_t itemId;
    std::uint32_t maxStack;
};

constexpr StackRow kStacks[] = {
    { 17056, 20 }, { 17031, 10 }, { 17032, 10 }, { 17020, 20 },
    { 17034, 20 }, { 17035, 20 }, { 17036, 20 }, { 17037, 20 }, { 17021, 20 },
    { 17038, 20 }, { 17026, 20 },
    { 17033, 5 }, { 21177, 100 },
    { 17057, 20 }, { 17058, 20 }, { 17030, 5 },
    { 6265, 1 }, { 5565, 5 },
    { 17028, 20 }, { 17029, 20 },
    { 5140, 20 }, { 5530, 20 },
    { 118, 5 }, { 858, 5 }, { 929, 5 }, { 1710, 5 }, { 3928, 5 }, { 13446, 5 },
    { 2455, 5 }, { 3385, 5 }, { 3827, 5 }, { 6149, 5 }, { 13443, 5 }, { 13444, 5 },
    { 1251, 20 }, { 2581, 20 }, { 3530, 20 }, { 3531, 20 }, { 6450, 20 },
    { 6451, 20 }, { 8544, 20 }, { 8545, 20 }, { 14529, 20 }, { 14530, 20 },
    { 20520, 20 },
    { 2947, 1 }, { 2946, 1 }, { 3135, 1 }, { 3108, 1 }, { 15326, 1 }, { 20814, 1 },
    // Class-consumable lines (oils stack one at a time, stones and poisons by the score).
    { 20744, 1 }, { 20746, 1 }, { 20750, 1 }, { 20749, 1 },
    { 20745, 1 }, { 20747, 1 }, { 20748, 1 },
    { 2862, 20 }, { 2863, 20 }, { 2871, 20 }, { 7964, 20 }, { 12404, 20 },
    { 3239, 20 }, { 3240, 20 }, { 3241, 20 }, { 7965, 20 }, { 12643, 20 },
    { 6947, 20 }, { 6949, 20 }, { 6950, 20 }, { 8926, 20 }, { 8927, 20 }, { 8928, 20 },
    { 2892, 20 }, { 2893, 20 }, { 8984, 20 }, { 8985, 20 }, { 20844, 20 },
    { 3775, 20 }, { 3776, 20 }, { 5237, 20 }, { 6951, 20 }, { 9186, 20 },
    // Named combat items (tea and sapper stack 10, the two potions 5).
    { 7676, 10 }, { 10646, 10 }, { 13455, 5 }, { 5634, 5 },
};

std::uint32_t MaxStack(std::uint32_t itemId)
{
    for (StackRow const& row : kStacks)
        if (row.itemId == itemId)
            return row.maxStack;
    return 0;
}

KitPlan Kit(std::uint8_t classId, std::uint8_t level, bool manaUser = true, std::uint16_t firstAid = 300)
{
    return BuildKit(KitFacts{ classId, level, manaUser, firstAid }, MaxStack);
}

std::vector<std::uint32_t> ItemsOfKind(KitPlan const& plan, KitKind kind)
{
    std::vector<std::uint32_t> items;
    for (std::size_t i = 0; i < plan.count; ++i)
        if (plan.slots[i].kind == kind)
            items.push_back(plan.slots[i].itemId);
    return items;
}

bool HasItem(KitPlan const& plan, std::uint32_t itemId)
{
    for (std::size_t i = 0; i < plan.count; ++i)
        if (plan.slots[i].itemId == itemId)
            return true;
    return false;
}

KitSlot const* FindSlot(KitPlan const& plan, std::uint32_t itemId)
{
    for (std::size_t i = 0; i < plan.count; ++i)
        if (plan.slots[i].itemId == itemId)
            return &plan.slots[i];
    return nullptr;
}

// Every reagent-using class at 60 plans the reagents TortoiseBots' InitReagents holds for that bracket, and no
// reagent from a bracket the bot has outgrown.
void TestReagentBrackets()
{
    std::vector<std::uint32_t> const mage = ItemsOfKind(Kit(kClassMage, 60), KitKind::Reagent);
    CHECK(mage == (std::vector<std::uint32_t>{ 17056, 17031, 17032, 17020 }));

    std::vector<std::uint32_t> const druid = ItemsOfKind(Kit(kClassDruid, 60), KitKind::Reagent);
    CHECK(druid == (std::vector<std::uint32_t>{ 17038, 17026 }));
    CHECK(!HasItem(Kit(kClassDruid, 60), 17034));
    CHECK(!HasItem(Kit(kClassDruid, 60), 17037));

    std::vector<std::uint32_t> const paladin = ItemsOfKind(Kit(kClassPaladin, 60), KitKind::Reagent);
    CHECK(paladin == (std::vector<std::uint32_t>{ 17033, 21177 }));

    std::vector<std::uint32_t> const shaman = ItemsOfKind(Kit(kClassShaman, 60), KitKind::Reagent);
    CHECK(shaman == (std::vector<std::uint32_t>{ 17057, 17058, 17030 }));

    std::vector<std::uint32_t> const warlock = ItemsOfKind(Kit(kClassWarlock, 60), KitKind::Reagent);
    CHECK(warlock == (std::vector<std::uint32_t>{ 6265, 5565 }));

    std::vector<std::uint32_t> const rogue = ItemsOfKind(Kit(kClassRogue, 60), KitKind::Reagent);
    CHECK(rogue == (std::vector<std::uint32_t>{ 5140, 5530 }));

    std::vector<std::uint32_t> const priest = ItemsOfKind(Kit(kClassPriest, 60), KitKind::Reagent);
    CHECK(priest == (std::vector<std::uint32_t>{ 17029 }));
    CHECK(ItemsOfKind(Kit(kClassPriest, 59), KitKind::Reagent) == (std::vector<std::uint32_t>{ 17028 }));

    CHECK(ItemsOfKind(Kit(kClassWarrior, 60), KitKind::Reagent).empty());
    CHECK(ItemsOfKind(Kit(kClassMage, 11), KitKind::Reagent).empty());
    CHECK(ItemsOfKind(Kit(kClassMage, 12), KitKind::Reagent) == (std::vector<std::uint32_t>{ 17056 }));
}

// A fresh hire of every reagent class carries at least one reagent, a potion, a bandage, food and drink. Rogues and
// warriors also get their thrown weapon. (Whether the reagent spell itself casts is a live-client check.)
void TestFreshHireKit()
{
    for (std::uint8_t classId : { kClassMage, kClassDruid, kClassPaladin, kClassShaman, kClassWarlock, kClassRogue })
    {
        KitPlan const plan = Kit(classId, 60);
        CHECK(!ItemsOfKind(plan, KitKind::Reagent).empty());
        CHECK(!ItemsOfKind(plan, KitKind::HealingPotion).empty());
        CHECK(!ItemsOfKind(plan, KitKind::ManaPotion).empty());
        CHECK(!ItemsOfKind(plan, KitKind::Bandage).empty());
        CHECK(autofood::PickFoodItem(60) != 0);
        CHECK(autofood::PickDrinkItem(60) != 0);
    }
    CHECK(HasItem(Kit(kClassRogue, 60), 20814));
    CHECK(HasItem(Kit(kClassWarrior, 60), 20814));
    CHECK(!HasItem(Kit(kClassMage, 60), 20814));
    CHECK(ItemsOfKind(Kit(kClassMage, 60, false), KitKind::ManaPotion).empty());
    CHECK(ItemsOfKind(Kit(kClassWarrior, 60, false), KitKind::DarkRune).empty());
}

void TestLadders()
{
    CHECK(HealingPotionForLevel(1) == 118);
    CHECK(HealingPotionForLevel(44) == 3928);
    CHECK(HealingPotionForLevel(45) == 13446);
    CHECK(ManaPotionForLevel(1) == 0);
    CHECK(ManaPotionForLevel(5) == 2455);
    CHECK(ManaPotionForLevel(49) == 13444);

    CHECK(BandageForSkill(0) == 1251);
    CHECK(BandageForSkill(19) == 1251);
    CHECK(BandageForSkill(20) == 2581);
    CHECK(BandageForSkill(174) == 8544);
    CHECK(BandageForSkill(225) == 14530);
    CHECK(BandageForSkill(300) == 14530);
    // A fresh hire has not trained First Aid: the level cap picks its bandage tier.
    CHECK(BandageSkillFor(60, 0) == 300);
    CHECK(BandageSkillFor(20, 0) == 100);
    CHECK(BandageForCharacter(60, 0) == 14530);
    CHECK(BandageForCharacter(20, 0) == 6450);
    CHECK(BandageForCharacter(60, 20) == 2581);   // a trained skill wins over the level fallback

    CHECK(ThrownForLevel(1) == 2947);
    CHECK(ThrownForLevel(10) == 2946);
    CHECK(ThrownForLevel(22) == 3108);
    CHECK(ThrownForLevel(60) == 20814);
    CHECK(WantsThrown(kClassRogue) && WantsThrown(kClassWarrior));
    CHECK(!WantsThrown(kClassMage) && !WantsThrown(kClassHunter) && !WantsThrown(kClassDruid));
    CHECK(kRestockIntervalMs == 3600000);
}

void TestBoundedTargets()
{
    KitPlan const mage = Kit(kClassMage, 60);
    KitSlot const* feather = FindSlot(mage, 17056);
    CHECK(feather && feather->want == 40 && feather->threshold == 40);   // two stacks of 20
    KitSlot const* heal = FindSlot(mage, 13446);
    CHECK(heal && heal->want == 5 && heal->threshold == 2);
    KitSlot const* bandage = FindSlot(mage, 14530);
    CHECK(bandage && bandage->want == 10 && bandage->threshold == 10);    // half a stack
    KitSlot const* rune = FindSlot(mage, 20520);
    CHECK(rune && rune->want == 10 && rune->threshold == 1);

    KitPlan const warlock = Kit(kClassWarlock, 60);
    KitSlot const* shard = FindSlot(warlock, 6265);
    CHECK(shard && shard->want == 2 && shard->threshold == 2);           // two shards, below the engine keep band

    KitPlan const warrior = Kit(kClassWarrior, 60, false);
    KitSlot const* thrown = FindSlot(warrior, 20814);
    CHECK(thrown && thrown->want == 1 && thrown->threshold == 1);
}

std::vector<std::uint32_t> ConsumablesOf(ConsumablePlan const& plan)
{
    std::vector<std::uint32_t> items;
    for (std::size_t i = 0; i < plan.count; ++i)
        items.push_back(plan.slots[i].itemId);
    return items;
}

// `.bot maintenance`'s class-consumable step: TB's AddConsumables lines by class and (for a priest) by spec, each
// line at the tier the level allows, kept at TB's count.
void TestClassConsumables()
{
    CHECK(ConsumablesOf(BuildConsumables(kClassMage, 1, false, MaxStack)).empty());   // no oil before level 5
    CHECK(ConsumablesOf(BuildConsumables(kClassMage, 45, false, MaxStack)) == (std::vector<std::uint32_t>{ 20749 }));
    CHECK(ConsumablesOf(BuildConsumables(kClassWarlock, 30, false, MaxStack)) == (std::vector<std::uint32_t>{ 20746 }));
    CHECK(ConsumablesOf(BuildConsumables(kClassPriest, 45, false, MaxStack)) == (std::vector<std::uint32_t>{ 20748 }));
    CHECK(ConsumablesOf(BuildConsumables(kClassPriest, 45, true, MaxStack)) == (std::vector<std::uint32_t>{ 20749 }));
    CHECK(ConsumablesOf(BuildConsumables(kClassPriest, 19, false, MaxStack)).empty());   // minor mana oil needs 20

    ConsumablePlan const warrior = BuildConsumables(kClassWarrior, 35, false, MaxStack);
    CHECK(ConsumablesOf(warrior) == (std::vector<std::uint32_t>{ 12404, 12643 }));
    CHECK(warrior.slots[0].want == 5 && warrior.slots[0].threshold == 5);
    CHECK(warrior.slots[1].want == 5 && warrior.slots[1].threshold == 5);
    CHECK(ConsumablesOf(BuildConsumables(kClassPaladin, 14, false, MaxStack)) ==
        (std::vector<std::uint32_t>{ 2863, 3240 }));

    ConsumablePlan const rogue = BuildConsumables(kClassRogue, 60, false, MaxStack);
    CHECK(ConsumablesOf(rogue) == (std::vector<std::uint32_t>{ 8928, 20844, 3776, 9186 }));
    CHECK(rogue.slots[0].want == 5);
    CHECK(ConsumablesOf(BuildConsumables(kClassRogue, 20, false, MaxStack)) ==
        (std::vector<std::uint32_t>{ 6947, 3775 }));
    CHECK(ConsumablesOf(BuildConsumables(kClassRogue, 19, false, MaxStack)).empty());   // poison starts at 20

    CHECK(ConsumablesOf(BuildConsumables(kClassHunter, 60, false, MaxStack)).empty());
    CHECK(ConsumablesOf(BuildConsumables(kClassShaman, 60, false, MaxStack)).empty());
    CHECK(ConsumablesOf(BuildConsumables(kClassDruid, 60, false, MaxStack)).empty());

    // An id the core does not carry is pruned, never planned as a zero-count slot.
    CHECK(ConsumablesOf(BuildConsumables(kClassMage, 45, false, [](std::uint32_t) { return 0u; })).empty());
}

CombatPlan Combat(std::uint8_t classId, std::uint8_t level, std::uint16_t engineering = 0, bool tank = false,
    bool healer = false)
{
    KitFacts facts;
    facts.classId = classId;
    facts.level = level;
    facts.engineeringSkill = engineering;
    facts.tank = tank;
    facts.healer = healer;
    return BuildCombatItems(facts, MaxStack);
}

std::vector<std::uint32_t> CombatItemsOf(CombatPlan const& plan)
{
    std::vector<std::uint32_t> items;
    for (std::size_t i = 0; i < plan.count; ++i)
        items.push_back(plan.slots[i].itemId);
    return items;
}

KitSlot const* CombatSlot(CombatPlan const& plan, std::uint32_t itemId)
{
    for (std::size_t i = 0; i < plan.count; ++i)
        if (plan.slots[i].itemId == itemId)
            return &plan.slots[i];
    return nullptr;
}

// The named combat items the field kit stocks for a hire, a maintained bot and a pool/free bot: each row only for the
// bot its own usefulness gate names, and a small bounded count below the stack.
void TestCombatItems()
{
    CombatPlan const rogue = Combat(kClassRogue, 60);
    CHECK(CombatItemsOf(rogue) == (std::vector<std::uint32_t>{ 7676, 5634 }));
    CHECK(CombatSlot(rogue, 7676)->want == 5 && CombatSlot(rogue, 7676)->threshold == 5);
    CHECK(CombatSlot(rogue, 5634)->want == 2 && CombatSlot(rogue, 5634)->threshold == 2);
    CHECK(CombatSlot(rogue, 7676)->kind == KitKind::CombatItem);
    CHECK(CombatItemsOf(Combat(kClassRogue, 59)) == (std::vector<std::uint32_t>{ 5634 }));
    CHECK(!CombatSlot(Combat(kClassMage, 60), 7676));

    // The Sapper Charge needs the item's own Engineering 205 and a damage role.
    CHECK(CombatSlot(Combat(kClassWarrior, 60, 205), 10646));
    CHECK(CombatSlot(Combat(kClassWarrior, 60, 205), 10646)->want == 5);
    CHECK(!CombatSlot(Combat(kClassWarrior, 60, 204), 10646));
    CHECK(!CombatSlot(Combat(kClassPriest, 60, 300, false, true), 10646));
    CHECK(!CombatSlot(Combat(kClassWarrior, 60, 0), 10646));

    // Greater Stoneshield: a tank spec from the potion's own level 46.
    CombatPlan const tank = Combat(kClassWarrior, 60, 0, true);
    CHECK(CombatSlot(tank, 13455));
    CHECK(CombatSlot(tank, 13455)->want == 2);
    CHECK(!CombatSlot(Combat(kClassWarrior, 45, 0, true), 13455));
    CHECK(CombatSlot(Combat(kClassWarrior, 46, 0, true), 13455));
    CHECK(!CombatSlot(Combat(kClassWarrior, 60, 0, false), 13455));
    CHECK(!CombatSlot(Combat(kClassDruid, 60, 0, false), 13455));

    // Free Action: everyone past the potion's own level 20.
    CHECK(CombatSlot(Combat(kClassMage, 20), 5634));
    CHECK(!CombatSlot(Combat(kClassMage, 19), 5634));

    // Order and the stack cap: a template the core does not carry plans nothing, a small stack bounds the keep count.
    CHECK(CombatItemsOf(Combat(kClassRogue, 60, 205, true)) ==
        (std::vector<std::uint32_t>{ 7676, 10646, 13455, 5634 }));
    CHECK(CombatItemsOf(BuildCombatItems(KitFacts{}, [](std::uint32_t) { return 0u; })).empty());
    KitFacts oneStack;
    oneStack.classId = kClassRogue;
    oneStack.level = 60;
    CombatPlan const capped = BuildCombatItems(oneStack, [](std::uint32_t itemId) { return itemId == 7676 ? 1u : 0u; });
    CHECK(CombatSlot(capped, 7676) && CombatSlot(capped, 7676)->want == 1);

    // The regular kit plans no combat item: they are their own step, so a hire's potion counts stay as they were.
    CHECK(ItemsOfKind(Kit(kClassRogue, 60), KitKind::CombatItem).empty());
}

// The run's `rest` order stocks a run member's rations only with the switch on, inside a live run, and with something short.
void TestRunRestStocksRations()
{
    CHECK(!autofood::RunRestStocksRations(false, true, true, true));    // TortoiseBots.AutoFood off
    CHECK(!autofood::RunRestStocksRations(true, false, true, true));    // no run, or an ended one (inActiveRun false)
    CHECK(!autofood::RunRestStocksRations(true, false, false, true));   // health short, but no live run
    CHECK(!autofood::RunRestStocksRations(true, true, false, false));   // nothing short
    CHECK(autofood::RunRestStocksRations(true, true, true, false));     // mana short
    CHECK(autofood::RunRestStocksRations(true, true, false, true));     // health short
    CHECK(autofood::PickDrinkItem(50) == 8766);                         // level 45-60 water

    // Only the short line is stocked: a full-health mana user gets water (one free bag slot is enough), a full-mana member food.
    autofood::RunRestRations const manaOnly = autofood::RunRestWants(true, false);
    CHECK(!manaOnly.food && manaOnly.drink);
    autofood::RunRestRations const healthOnly = autofood::RunRestWants(false, true);
    CHECK(healthOnly.food && !healthOnly.drink);
    autofood::RunRestRations const both = autofood::RunRestWants(true, true);
    CHECK(both.food && both.drink);
    autofood::RunRestRations const neither = autofood::RunRestWants(false, false);
    CHECK(!neither.food && !neither.drink);
}

} // namespace

int main()
{
    std::printf("Starting TortoiseBots field kit policy tests...\n");
    TestReagentBrackets();
    std::printf("  [PASS] reagent brackets\n");
    TestFreshHireKit();
    std::printf("  [PASS] fresh hire kit per class\n");
    TestLadders();
    std::printf("  [PASS] potion, bandage and thrown ladders\n");
    TestBoundedTargets();
    std::printf("  [PASS] bounded top-up targets\n");
    TestClassConsumables();
    std::printf("  [PASS] class consumable lines\n");
    TestCombatItems();
    std::printf("  [PASS] named combat items\n");
    TestRunRestStocksRations();
    std::printf("  [PASS] dungeon-run rest rations\n");
    std::printf("All field kit policy tests passed (%d checks).\n", checks);
    return 0;
}
