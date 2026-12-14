// Standalone test of spec-choice pure policy (forever/src/slice/SliceSpecPolicy.h & SliceHybridPolicy.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_spec_choice.cpp -o /tmp/test_spec_choice && /tmp/test_spec_choice
#include "forever/src/slice/SliceSpecPolicy.h"
#include "forever/src/slice/SliceHybridPolicy.h"

#include <cstdio>
#include <vector>

namespace sp = TortoiseBots::slice::spec;
namespace hy = TortoiseBots::slice::hybrid;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

// #1029 follow-up #5: a spec-only write (or a spec clear) on a bot a run, a fill, the dungeon finder or a crew holds is refused, even when
// the holder's role and the bot's lasting role agree (a run leader whose lasting role is already tank).
static void TestSpecWriteRefused()
{
    CHECK(sp::SpecWriteRefused(false, 2, hy::RoleTank, hy::RoleTank, true));      // the reported case: a run's tank gets a dps tree
    CHECK(sp::SpecWriteRefused(false, -1, hy::RoleTank, hy::RoleTank, true));     // a spec clear is a write too
    CHECK(sp::SpecWriteRefused(false, 2, hy::RoleDps, hy::RoleTank, false));      // the old temporary-role rule
    CHECK(!sp::SpecWriteRefused(false, 2, hy::RoleTank, hy::RoleTank, false));    // no holder, no temporary role: allowed
    CHECK(!sp::SpecWriteRefused(true, 2, hy::RoleTank, hy::RoleTank, true));      // a write that sets a role is the holder's own
    CHECK(!sp::SpecWriteRefused(false, -2, hy::RoleTank, hy::RoleTank, true));    // tab untouched: no kit write
}

int main()
{
    TestSpecWriteRefused();

    // 1. Node-to-tab layout clustering (matches TbDashboard.cpp:1157-1189)
    {
        std::vector<sp::TraitNodeLayout> nodes;
        // Tab 0 at x=100..700 (8 nodes)
        for (int i = 0; i < 8; ++i)
            nodes.push_back({100 + i, 100 + (i % 4) * 600, 100 + (i / 4) * 600});
        // Tab 1 at x=4000..5800 (8 nodes)
        for (int i = 0; i < 8; ++i)
            nodes.push_back({200 + i, 4000 + (i % 4) * 600, 100 + (i / 4) * 600});
        // Tab 2 at x=8000..9800 (8 nodes)
        for (int i = 0; i < 8; ++i)
            nodes.push_back({300 + i, 8000 + (i % 4) * 600, 100 + (i / 4) * 600});
        // Hidden node far below row 6 (row 10) and orphan node (< 8 in cluster)
        nodes.push_back({900, 12000, 100});
        nodes.push_back({901, 100, 100 + 10 * 600});

        auto const map = sp::BuildNodeTabMap(nodes);
        CHECK(map.size() == 24);
        CHECK(map.at(100) == 0);
        CHECK(map.at(107) == 0);
        CHECK(map.at(200) == 1);
        CHECK(map.at(307) == 2);
        CHECK(map.find(900) == map.end());
        CHECK(map.find(901) == map.end());
    }

    // 2. PickSpecTab: forced override wins, else max points at level >= 10, else class default
    CHECK(sp::PickSpecTab(sp::ClassWarrior, 20, -1, 0, 0, 0) == 0);  // arms default
    CHECK(sp::PickSpecTab(sp::ClassWarrior, 20, -1, 2, 9, 0) == 1);  // fury talents
    CHECK(sp::PickSpecTab(sp::ClassWarrior, 9, -1, 0, 5, 0) == 0);   // under 10 ignores points
    CHECK(sp::PickSpecTab(sp::ClassWarrior, 20, 2, 0, 11, 0) == 2);  // .tb spec overrides talents
    CHECK(sp::PickSpecTab(sp::ClassPriest, 20, -1, 0, 0, 11) == 2);  // shadow
    CHECK(sp::PickSpecTab(sp::ClassMage, 20, -1, 0, 0, 0) == 1);     // fire default
    CHECK(sp::PickSpecTab(sp::ClassMage, 20, -1, 0, 0, 11) == 2);    // frost
    CHECK(sp::PickSpecTab(sp::ClassDruid, 20, -1, 11, 0, 0) == 0);   // balance

    // 3. ResolveKitSpecTab: a forced spec wins, except that a forced tank tree gives way to a forced non-tank role; otherwise
    // the role overrides tank/non-tank prot
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 20, -1, hy::RoleTank, 11, 0, 0) == 2);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 20, -1, hy::RoleTank, 0, 11, 0) == 2);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 6, -1, hy::RoleTank, 0, 0, 0) == 2);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleTank, 11, 0, 0) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleTank, 0, 0, 11) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 6, -1, hy::RoleTank, 0, 0, 0) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassDruid, 20, -1, hy::RoleTank, 11, 0, 0) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassDruid, 20, -1, hy::RoleTank, 0, 0, 11) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 20, -1, hy::RoleTank | hy::RoleDps, 0, 0, 11) == 2);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleTank | hy::RoleDps, 0, 11, 0) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 20, -1, hy::RoleDps, 0, 0, 11) == 0);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleDps, 0, 11, 0) == 2);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleHealer, 0, 11, 0) == 0);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 20, 1, hy::RoleDps, 11, 0, 0) == 1);

    // #1029: a forced tank tree gives way to a forced non-tank role; every other forced spec still wins.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleDps, 0, 5, 31) == 2);     // forced protection, ordered dps -> retribution
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleHealer, 0, 5, 31) == 0);  // forced protection, ordered healer -> holy
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 40, 2, hy::RoleDps, 0, 5, 31) == 0);     // forced protection, ordered dps -> arms
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 0, hy::RoleDps, 0, 5, 31) == 0);     // forced holy stays holy
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleTank, 0, 5, 31) == 1);    // forced protection + tank role stays protection
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleTank | hy::RoleDps, 0, 5, 31) == 1);  // a role that still holds the tank bit keeps it

    // A role that is not the bot's own lasting role (a run, the dungeon finder or a group fill holds it for a while) does not disarm a
    // forced tank spec: the gear resolver and the combat kit stay on the forced tab, because the talents and gear behind them are the tank's.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleHealer, 0, 5, 31, false) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleDps, 0, 5, 31, false) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 40, 2, hy::RoleDps, 0, 5, 31, false) == 2);

    // #1029: only the bot's own lasting role (PlayerbotAIStorage: a `.tb role` / `.bot role` order, a hire's) may disarm a forced tank
    // tree; the forced role also holds a temporary one, so the caller maps the lasting role into the flag this way.
    CHECK(hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleDps));         // `.tb role <bot> dps`, a hire ordered dps
    CHECK(hy::RoleIsOwnOrder(hy::RoleHealer, hy::RoleHealer));   // `.tb role <bot> healer`
    CHECK(!hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleNone));       // a run demoting an automatic tank
    CHECK(!hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleTank));       // a run demoting a bot whose owner ordered tank
    CHECK(!hy::RoleIsOwnOrder(hy::RoleHealer, hy::RoleDps));     // a group fill's healer over the owner's dps
    CHECK(!hy::RoleIsOwnOrder(hy::RoleNone, hy::RoleNone));
    // The caller's mapping end to end: the same dps role keeps a forced protection tank on its tank kit when a run set it, and drops it
    // to retribution when the owner ordered it.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleDps, 0, 5, 31, hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleTank)) == 1);
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleDps, 0, 5, 31, hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleDps)) == 2);
    CHECK(sp::ResolveKitSpecTab(sp::ClassWarrior, 40, 2, hy::RoleDps, 0, 5, 31, hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleNone)) == 2);

    // #1029: this same resolution feeds the Righteous Fury rule (PaladinKitDropsRighteousFury): a temporary dps role keeps a forced
    // protection tank on its tank kit, so its aura stays, while the owner's dps order and any non-protection spec drop it.
    CHECK(!hy::PaladinKitDropsRighteousFury(sp::ClassPaladin,
        sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleDps, 0, 5, 31, hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleTank))));  // run demotion
    CHECK(hy::PaladinKitDropsRighteousFury(sp::ClassPaladin,
        sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 1, hy::RoleDps, 0, 5, 31, hy::RoleIsOwnOrder(hy::RoleDps, hy::RoleDps))));    // owner dps
    // `.tb spec` writes no role: a cleared spec (-1) with retribution talents resolves to retribution, protection talents to protection.
    CHECK(hy::PaladinKitDropsRighteousFury(sp::ClassPaladin, sp::ResolveKitSpecTab(sp::ClassPaladin, 40, -1, hy::RoleNone, 0, 5, 31)));
    CHECK(!hy::PaladinKitDropsRighteousFury(sp::ClassPaladin, sp::ResolveKitSpecTab(sp::ClassPaladin, 40, -1, hy::RoleNone, 0, 31, 5)));

    // 3b. A forced role names the class's single tree for that role, so the
    // role alone re-targets gear without a respec.
    // Healer: holy/restoration, even with the points in a damage tree.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleHealer, 0, 0, 11) == 0);  // ret -> holy
    CHECK(sp::ResolveKitSpecTab(sp::ClassDruid, 20, -1, hy::RoleHealer, 11, 0, 0) == 2);    // balance -> restoration
    CHECK(sp::ResolveKitSpecTab(sp::ClassDruid, 20, -1, hy::RoleHealer, 0, 11, 0) == 2);    // feral -> restoration
    CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 20, -1, hy::RoleHealer, 11, 0, 0) == 2);   // elemental -> restoration
    CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 20, -1, hy::RoleHealer, 0, 11, 0) == 2);   // enhancement -> restoration
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleHealer, 0, 0, 11) == 1);   // shadow -> holy
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleHealer, 11, 0, 0) == 0);   // discipline stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleHealer, 0, 11, 0) == 1);   // holy stays
    // A healer|damage bitmask never drops the priest healer into Shadow.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleHealer | hy::RoleDps, 0, 0, 11) == 1);
    // Damage: a paladin and a priest have one damage tree; the others keep theirs.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleDps, 11, 0, 0) == 2);    // holy -> retribution
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, -1, hy::RoleDps, 0, 0, 11) == 2);    // retribution stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleDps, 11, 0, 0) == 2);     // discipline -> shadow
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleDps, 0, 11, 0) == 2);     // holy -> shadow
    CHECK(sp::ResolveKitSpecTab(sp::ClassPriest, 20, -1, hy::RoleDps, 0, 0, 11) == 2);     // shadow stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 20, -1, hy::RoleDps, 11, 0, 0) == 0);     // elemental stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 20, -1, hy::RoleDps, 0, 11, 0) == 1);     // enhancement stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassDruid, 20, -1, hy::RoleDps, 11, 0, 0) == 0);      // balance stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassDruid, 20, -1, hy::RoleDps, 0, 11, 0) == 1);      // feral stays
    CHECK(sp::ResolveKitSpecTab(sp::ClassRogue, 20, -1, hy::RoleDps, 0, 0, 11) == 2);      // subtlety stays
    // An explicit `.tb spec` outranks the role.
    CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 20, 2, hy::RoleHealer, 11, 0, 0) == 2);

    // 4. DefaultSpecRole: DPS specs on hybrid classes resolve to RoleDps, not RoleHealer
    CHECK(sp::DefaultSpecRole(sp::ClassPriest, 20, 2) == hy::RoleDps);     // shadow
    CHECK(sp::DefaultSpecRole(sp::ClassPriest, 20, 0) == hy::RoleHealer);  // disc
    CHECK(sp::DefaultSpecRole(sp::ClassPaladin, 20, 2) == hy::RoleDps);    // ret
    CHECK(sp::DefaultSpecRole(sp::ClassPaladin, 20, 1) == hy::RoleTank);   // prot
    CHECK(sp::DefaultSpecRole(sp::ClassShaman, 20, 0) == hy::RoleDps);     // ele
    CHECK(sp::DefaultSpecRole(sp::ClassShaman, 20, 1) == hy::RoleDps);     // enh
    CHECK(sp::DefaultSpecRole(sp::ClassShaman, 20, 2) == hy::RoleHealer);  // resto
    CHECK(sp::DefaultSpecRole(sp::ClassDruid, 5, 2) == hy::RoleDps);       // under 10 leveling
    CHECK(sp::DefaultSpecRole(sp::ClassDruid, 20, 0) == hy::RoleDps);      // balance
    CHECK(sp::DefaultSpecRole(sp::ClassDruid, 20, 1) == hy::RoleDps);      // cat
    CHECK(sp::DefaultSpecRole(sp::ClassDruid, 20, 2) == hy::RoleHealer);   // resto

    // 5. ResolveGroupRole with defaultRole
    {
        hy::GroupMemberRoleInfo shadow{1, 5 /*priest*/, hy::RoleNone, false, false, false, false, true, hy::RoleDps};
        std::vector<hy::GroupMemberRoleInfo> solo{shadow};
        CHECK(hy::ResolveGroupRole(shadow, solo, true) == hy::RoleDps);

        // Shaman is never a tank: even with LFG tank bit or tankSignal, role stays melee/caster/healer.
        hy::GroupMemberRoleInfo enhShaman{2, hy::ClassShaman, hy::RoleNone, true /*lfgTank*/, false, false, true /*tankSignal*/, true, hy::RoleDps};
        std::vector<hy::GroupMemberRoleInfo> enhGroup{enhShaman};
        CHECK(hy::ResolveGroupRole(enhShaman, enhGroup, true) == hy::RoleDps);
        CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 60, -1, hy::RoleTank, 0, 31, 0) == 1);
        CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 60, -1, hy::RoleTank, 31, 0, 0) == 0);
        CHECK(sp::ResolveKitSpecTab(sp::ClassShaman, 60, -1, hy::RoleTank, 0, 0, 31) == 2);
    }

    // 6. ParseSpecArg
    {
        int tab = -99;
        CHECK(sp::ParseSpecArg(sp::ClassWarrior, "1", tab) && tab == 1);
        CHECK(sp::ParseSpecArg(sp::ClassWarrior, "fury", tab) && tab == 1);
        CHECK(sp::ParseSpecArg(sp::ClassWarrior, "none", tab) && tab == -1);
        CHECK(sp::ParseSpecArg(sp::ClassPriest, "shadow", tab) && tab == 2);
        CHECK(sp::ParseSpecArg(sp::ClassDruid, "cat", tab) && tab == 1);
        CHECK(sp::ParseSpecArg(sp::ClassHunter, "bm", tab) && tab == 0);
        CHECK(!sp::ParseSpecArg(sp::ClassWarrior, "shadow", tab));
        CHECK(!sp::ParseSpecArg(sp::ClassWarrior, "3", tab));
    }

    // 7. #1029: a role order and a protection-tab spec order settle each other so the last one wins.
    CHECK(sp::ProtectionTreeTab(sp::ClassWarrior) == 2);
    CHECK(sp::ProtectionTreeTab(sp::ClassPaladin) == 1);
    CHECK(sp::ProtectionTreeTab(sp::ClassDruid) == -1);   // feral is bear and cat at once
    CHECK(sp::ProtectionTreeTab(sp::ClassShaman) == -1);
    {
        // `.tb spec <paladin> protection` on an automatic role: the tab is a tank order, so the role follows it.
        sp::RoleSpecOrder s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 1, -1});
        CHECK(s.roleSet && s.role == hy::RoleTank && s.lasting && s.specTab == 1);
        s = sp::SettleRoleSpecOrder(sp::ClassWarrior, {false, 0, false, 2, -1});
        CHECK(s.roleSet && s.role == hy::RoleTank && s.lasting);
        // `.tb spec <druid> 1` names no single role (bear and cat share the feral tree).
        s = sp::SettleRoleSpecOrder(sp::ClassDruid, {false, 0, false, 1, -1});
        CHECK(!s.roleSet);
        // An owner's dps role order supersedes a stored protection tab this write does not name.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleDps, true, -2, 1});
        CHECK(s.specTab == -1 && s.role == hy::RoleDps);
        // A run's or a group fill's temporary dps leaves the stored tab alone (its lasting role still holds it).
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleDps, false, -2, 1});
        CHECK(s.specTab == -2);
        // An owner's tank order, and a write that names neither, leave it too.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleTank, true, -2, 1});
        CHECK(s.specTab == -2);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, -2, 1});
        CHECK(s.specTab == -2 && !s.roleSet);
        // The chain a bot with no brain takes: an owner's lasting dps order stores its role and clears the stored protection tab
        // (`.tb role <paladin> dps`), then `.tb spec <paladin> protection` settles against that stored tab while naming no role of its
        // own, so the tab becomes the lasting tank order the protection kit follows.
        sp::RoleSpecOrder dps = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleDps, true, -2, 1});
        CHECK(dps.specTab == -1 && dps.role == hy::RoleDps && dps.lasting);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 1, dps.specTab});
        CHECK(s.roleSet && s.role == hy::RoleTank && s.lasting && s.specTab == 1);
        // Protection then another tree: the newer spec order writes that tree's role, so a holy paladin is a healer and a retribution
        // paladin, an arms warrior or a fury warrior is damage, and none of them is read as the party's tank while it plays that kit
        // (an explicit damage role also outranks a Defensive Stance or a shield left over).
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 0, 1, hy::RoleTank, hy::RoleTank});
        CHECK(s.roleSet && s.role == hy::RoleHealer && s.lasting && s.specTab == 0);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 2, 2, hy::RoleTank, hy::RoleTank});
        CHECK(s.roleSet && s.role == hy::RoleDps && s.lasting);
        s = sp::SettleRoleSpecOrder(sp::ClassWarrior, {false, 0, false, 0, 2, hy::RoleTank, hy::RoleTank});
        CHECK(s.roleSet && s.role == hy::RoleDps && s.lasting);
        // An active temporary role (a run's, a fill's) is its holder's: the caller refuses a spec order in that state, and the settle
        // leaves both stored roles alone.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 2, 1, hy::RoleTank, hy::RoleDps});
        CHECK(!s.roleSet && !s.lasting);
        // A temporary tank over a lasting non-tank is not the protection order's role: the settle leaves both alone.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 0, 1, hy::RoleNone, hy::RoleTank});
        CHECK(!s.roleSet && !s.lasting);
        // `.tb spec auto` names no tree, so the tank role the protection order set stays (the kit follows the role).
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, -1, 1, hy::RoleTank});
        CHECK(!s.roleSet && !s.lasting);
        // Protection again re-sets the tank order after such a change.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 1, 0, hy::RoleNone});
        CHECK(s.roleSet && s.role == hy::RoleTank && s.lasting);
        // The engine-visible chain: protection stores the lasting tank role, then holy writes the healer role in the same settle.
        sp::RoleSpecOrder prot = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 1, -1, hy::RoleNone});
        CHECK(prot.roleSet && prot.role == hy::RoleTank && prot.lasting);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 0, prot.specTab, prot.role, prot.role});
        CHECK(s.roleSet && s.role == hy::RoleHealer && s.lasting && s.specTab == 0);
        // The kit follows the tab and the new role: holy or retribution, never the protection kit the old role named.
        CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, s.specTab, s.role, 0, 5, 31) == 0);
        CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, 2, hy::RoleDps, 0, 5, 31) == 2);
        // A spec order also settles a stored healing or damage role for a warrior or paladin: the named tree's role replaces it, so the
        // reported role and the kit never disagree (holy is a healer, retribution and arms are damage).
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 2, 0, hy::RoleHealer, hy::RoleHealer});
        CHECK(s.roleSet && s.role == hy::RoleDps && s.lasting);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {false, 0, false, 0, 2, hy::RoleDps, hy::RoleDps});
        CHECK(s.roleSet && s.role == hy::RoleHealer && s.lasting);
        // The mirror: an owner's lasting tank order drops a stored tab in another tree (cleared, never re-spent), so the role's own
        // protection kit plays instead of leaving a tank on its damage kit.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleTank, true, -2, 2, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -1 && s.role == hy::RoleTank);
        s = sp::SettleRoleSpecOrder(sp::ClassWarrior, {true, hy::RoleTank, true, -2, 0, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -1);
        CHECK(sp::ResolveKitSpecTab(sp::ClassPaladin, 40, -1, hy::RoleTank, 0, 5, 31) == 1);
        // A stored protection tab, an automatic tab, and a temporary tank order are left alone.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleTank, true, -2, 1, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -2);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleTank, true, -2, -1, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -2);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleTank, false, -2, 2, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -2);
        // A newer healer or damage role order drops a pinned tab of the other role too: a retribution paladin ordered to heal plays holy,
        // a holy paladin ordered to damage plays retribution, and a fury warrior keeps its damage tree (same role).
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleHealer, true, -2, 2, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -1);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleDps, true, -2, 0, hy::RoleHealer, hy::RoleHealer});
        CHECK(s.specTab == -1);
        s = sp::SettleRoleSpecOrder(sp::ClassWarrior, {true, hy::RoleDps, true, -2, 1, hy::RoleDps, hy::RoleDps});
        CHECK(s.specTab == -2);
        // A lasting role release (`.tb role <bot> none`, `.bot role <bot> clear`) is the newer order too: the tab an earlier
        // order pinned goes with the role, so the bot returns to its own spec and talents instead of the pin keeping its kit
        // (a protection pin alone kept a released paladin or warrior the tank).
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleNone, true, -2, 1, hy::RoleTank, hy::RoleTank});
        CHECK(s.roleSet && s.role == hy::RoleNone && s.specTab == -1);
        s = sp::SettleRoleSpecOrder(sp::ClassWarrior, {true, hy::RoleNone, true, -2, 2, hy::RoleTank, hy::RoleTank});
        CHECK(s.specTab == -1);
        // The rule is the release's, not the protection tree's: a priest's shadow pin goes too and its talents pick the spec.
        s = sp::SettleRoleSpecOrder(sp::ClassPriest, {true, hy::RoleNone, true, -2, 2, hy::RoleHealer, hy::RoleDps});
        CHECK(s.roleSet && s.role == hy::RoleNone && s.specTab == -1);
        // A temporary release (a run's, a fill's: lasting false) leaves the owner's spec alone, and a write that names a tab
        // is not this rule's.
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleNone, false, -2, 1, hy::RoleTank, hy::RoleTank});
        CHECK(s.specTab == -2);
        s = sp::SettleRoleSpecOrder(sp::ClassPaladin, {true, hy::RoleNone, true, 0, 1, hy::RoleTank, hy::RoleTank});
        CHECK(s.specTab == 0);
    }

    if (g_fail)
    {
        std::printf("RESULT: FAIL (%d of %d checks)\n", g_fail, g_checks);
        return 1;
    }
    std::printf("RESULT: PASS (%d checks)\n", g_checks);
    return 0;
}
