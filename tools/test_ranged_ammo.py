"""A geared warrior or rogue with a bow, gun or crossbow gets matching ammo (a warrior tank's stand pull never fired
with a gun and no ammo). Compiles the production ammo body against stubs, and pins its callers.

Run:
  python3 tools/test_ranged_ammo.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
HOST = ROOT / "forever/src/host"

STUBS = r'''
#include <cassert>
#include <cstdint>
#include <set>
#include "runtime/policy/class/HunterStarterAmmoPolicy.h"
using uint32 = uint32_t;
enum { CLASS_WARRIOR = 1, CLASS_HUNTER = 3, CLASS_ROGUE = 4, CLASS_MAGE = 8 };
enum { INVENTORY_SLOT_BAG_0 = 255, EQUIPMENT_SLOT_RANGED = 17 };
enum { ITEM_SUBCLASS_WEAPON_BOW = 2, ITEM_SUBCLASS_WEAPON_GUN = 3, ITEM_SUBCLASS_WEAPON_THROWN = 16,
       ITEM_SUBCLASS_WEAPON_CROSSBOW = 18 };
enum class ItemContext { NONE };
struct ItemTemplate { uint32 sub; uint32 GetSubClass() const { return sub; } };
struct Item { ItemTemplate proto; ItemTemplate const* GetTemplate() const { return &proto; } };
struct Mgr { ItemTemplate any{0}; ItemTemplate const* GetItemTemplate(uint32) { return &any; } } mgr;
#define sObjectMgr (&mgr)
struct Player
{
    int cls; Item* ranged; std::set<uint32> bags; uint32 ammo = 0;
    int GetClass() const { return cls; }
    uint8_t GetLevel() const { return 30; }
    Item* GetItemByPos(int, int) { return ranged; }
    void SetPreferDrawableAmmo(bool) {}
    void AutoSelectAmmo() { ammo = bags.empty() ? 0 : *bags.begin(); }
    uint32 GetItemCount(uint32 id) { return bags.count(id); }
    void StoreNewItemInBestSlots(uint32 id, uint32, ItemContext) { bags.insert(id); }
};
uint32 AmmoItemIdCompat(Player* bot) { return bot->ammo; }
bool EnsureHunterStarterWeapon(Player*) { return true; }
'''

MAIN = r'''
static uint32 Supplied(int cls, uint32 sub)
{
    Item weapon{{sub}};
    Player bot{cls, &weapon, {}};
    EnsureHunterStarterAmmo(&bot);
    assert(bot.bags.size() == (bot.ammo ? 1u : 0u));
    return bot.ammo;
}
int main()
{
    for (int cls : {CLASS_WARRIOR, CLASS_ROGUE, CLASS_HUNTER})
    {
        assert(Supplied(cls, ITEM_SUBCLASS_WEAPON_GUN) == 3033);      // Solid Shot at 30
        assert(Supplied(cls, ITEM_SUBCLASS_WEAPON_BOW) == 3030);      // Razor Arrow at 30
        assert(Supplied(cls, ITEM_SUBCLASS_WEAPON_CROSSBOW) == 3030);
        assert(Supplied(cls, ITEM_SUBCLASS_WEAPON_THROWN) == 0);
    }
    assert(Supplied(CLASS_MAGE, ITEM_SUBCLASS_WEAPON_GUN) == 0);
}
'''


def body(text, signature):
    start = text.index(signature)
    return text[start:text.index("\n}", start) + 2]


class RangedAmmo(unittest.TestCase):
    @unittest.skipUnless(shutil.which("g++"), "no g++")
    def test_ammo_body(self):
        source = (HOST / "TbHostPetFactory.cpp").read_text()
        code = STUBS + body(source, "void EnsureHunterStarterAmmo(Player* bot)\n{") + MAIN
        with tempfile.TemporaryDirectory() as temp:
            cpp, exe = pathlib.Path(temp) / "t.cpp", pathlib.Path(temp) / "t"
            cpp.write_text(code)
            subprocess.run(["g++", "-std=c++17", "-I", str(ROOT), str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_gearup_and_hire_kit_supply_ammo(self):
        gearup = (HOST / "TbGearup.cpp").read_text()
        loop = gearup[gearup.index("GearUpTarget(reply, target, role"):]
        self.assertIn("p11::EnsureHunterStarterAmmo(target);", loop)
        kit = (HOST / "TbFieldKit.cpp").read_text()
        self.assertIn("p11::EnsureHunterStarterAmmo(bot);", body(kit, "Summary Stock(Player* bot)\n{"))

    def test_broken_ranged_weapon_is_a_blocker(self):
        source = (ROOT / "ai/playerbot/strategy/generic/PullStrategy.cpp").read_text()
        blocker = body(source, "PullRangedBlocker PullStrategy::GetRangedBlocker(float distance) const\n{")
        self.assertIn("if (rangedWeapon->IsBroken())\n            return PullRangedBlocker::NoWeapon;", blocker)
        self.assertLess(blocker.index("rangedWeapon->IsBroken()"), blocker.index("bool trained"))

    def test_thrown_weapon_counts_as_trained_with_the_skill(self):
        source = (ROOT / "ai/playerbot/strategy/generic/PullStrategy.cpp").read_text()
        blocker = body(source, "PullRangedBlocker PullStrategy::GetRangedBlocker(float distance) const\n{")
        self.assertIn("kSkillThrown = 176", source)
        self.assertIn(
            "case ITEM_SUBCLASS_WEAPON_THROWN: trained = ai->HasSkill(static_cast<SkillType>(kSkillThrown));",
            blocker)
        self.assertNotIn("ITEM_SUBCLASS_WEAPON_THROWN: trained = false", source)


if __name__ == "__main__":
    unittest.main()
