// Core-free spec-choice policy for ForeverCore traits and `.tb spec` overrides.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace TortoiseBots
{
namespace slice
{
namespace spec
{
enum ClassId : unsigned
{
    ClassWarrior = 1,
    ClassPaladin = 2,
    ClassHunter = 3,
    ClassRogue = 4,
    ClassPriest = 5,
    ClassShaman = 7,
    ClassMage = 8,
    ClassWarlock = 9,
    ClassDruid = 11,
};

struct TraitNodeLayout
{
    std::int32_t nodeId = 0;
    std::int32_t posX = 0;
    std::int32_t posY = 0;
};

// Classic talent tabs sit side by side in one trait tree, separated by >= 1500 in X;
// hidden nodes sit outside rows 0..6 or in small clusters (< 8 nodes).
inline std::unordered_map<std::int32_t, int> BuildNodeTabMap(std::vector<TraitNodeLayout> const& nodes)
{
    std::unordered_map<std::int32_t, int> result;
    if (nodes.empty())
        return result;

    std::vector<std::int32_t> ys;
    ys.reserve(nodes.size());
    for (TraitNodeLayout const& n : nodes)
        ys.push_back(n.posY);
    std::sort(ys.begin(), ys.end());

    std::int32_t topY = ys.front();
    for (std::int32_t y : ys)
    {
        if (std::count_if(ys.begin(), ys.end(), [y](std::int32_t o) { return std::abs(o - y) <= 100; }) >= 3)
        {
            topY = y;
            break;
        }
    }

    struct Placed { std::int32_t nodeId; std::int32_t x; };
    std::vector<Placed> placed;
    placed.reserve(nodes.size());
    for (TraitNodeLayout const& n : nodes)
    {
        std::int32_t const row = static_cast<std::int32_t>(std::lround(double(n.posY - topY) / 600.0));
        if (row < 0 || row > 6)
            continue;
        placed.push_back({ n.nodeId, n.posX });
    }
    if (placed.empty())
        return result;

    std::sort(placed.begin(), placed.end(), [](Placed const& a, Placed const& b) { return a.x < b.x; });

    std::vector<std::vector<Placed>> tabs(1);
    for (size_t i = 0; i < placed.size(); ++i)
    {
        if (i > 0 && placed[i].x - placed[i - 1].x >= 1500)
            tabs.emplace_back();
        tabs.back().push_back(placed[i]);
    }
    tabs.erase(std::remove_if(tabs.begin(), tabs.end(), [](std::vector<Placed> const& t) { return t.size() < 8; }), tabs.end());

    for (size_t t = 0; t < tabs.size() && t < 3; ++t)
        for (Placed const& p : tabs[t])
            result[p.nodeId] = static_cast<int>(t);

    return result;
}

inline int DefaultClassSpecTab(unsigned classId)
{
    switch (classId)
    {
        case ClassMage:
        case ClassRogue:
        case ClassHunter:
            return 1;
        case ClassDruid:
        case ClassShaman:
            return 2;
        default:
            return 0;
    }
}

inline int PickSpecTab(unsigned classId, std::uint32_t level, int forcedSpecTab, int tab0, int tab1, int tab2)
{
    if (forcedSpecTab >= 0 && forcedSpecTab <= 2)
        return forcedSpecTab;

    int const total = tab0 + tab1 + tab2;
    if (level >= 10 && total > 0)
    {
        int const counts[3] = { tab0, tab1, tab2 };
        int best = 0;
        for (int i = 1; i < 3; ++i)
            if (counts[i] > counts[best])
                best = i;
        return best;
    }

    return DefaultClassSpecTab(classId);
}

// The tab a class's protection (tank) kit plays, where the tank kit is a talent tree of its own: warrior 2, paladin 1. A druid's feral tree
// is bear and cat at once, so its tab names no single role. -1 = the class has no such tree.
inline int ProtectionTreeTab(unsigned classId)
{
    if (classId == ClassWarrior)
        return 2;
    if (classId == ClassPaladin)
        return 1;
    return -1;
}

// The two writes that name a role and a spec tab (issue #1029): `.tb role` / `.bot role` set a role, `.tb spec` a tab, and `.bot role <spec>`
// both. A later order settles the earlier one, as a bare `.bot role` word drops the tab an earlier spec word set, so the two never disagree
// about the kit the bot plays.
struct RoleSpecOrder
{
    bool roleSet = false;     // this write sets a role
    std::uint8_t role = 0;    // 1 tank, 2 healer, 4 damage (SliceHybridPolicy.h)
    bool lasting = false;     // the bot's own order; a role a run, the dungeon finder or a group fill holds leaves it false
    int specTab = -2;         // -2 untouched, -1 cleared, 0..2 forced
    int storedSpecTab = -1;   // the forced tab before this write
    std::uint8_t storedLasting = 0;   // the bot's lasting role before this write (1 tank, 2 healer, 4 damage, 0 none)
    std::uint8_t storedRole = 0;      // the active forced role before this write
};

inline RoleSpecOrder SettleRoleSpecOrder(unsigned classId, RoleSpecOrder order)
{
    int const protTab = ProtectionTreeTab(classId);
    // A protection-tab write is a tank order when the write names no role: the tab says the bot plays the tank kit, so the role follows (the
    // way a `.bot role <protection>` word sets both). Without this an owner's earlier dps role would still disarm the tab it just set.
    if (protTab >= 0 && order.specTab == protTab && !order.roleSet)
    {
        order.roleSet = true;
        order.role = 1 /*RoleTank*/;
        order.lasting = true;
    }
    // A spec write onto another tree is the newer role order too: a holy, retribution, arms or fury order makes a warrior or paladin the role that
    // tree plays, and writes it to the lasting role, so the kit, the reported role and a released temporary role all agree (a stored healing
    // role no longer survives a retribution order, or the reverse). An active temporary role (a run's, a fill's) is left to its own holder: the
    // caller refuses a spec order in that state. An explicit damage or healing role also keeps a Defensive Stance or a held shield from reading
    // the bot as a tank again.
    bool const temporary = order.storedRole != 0 && order.storedRole != order.storedLasting;
    if (protTab >= 0 && !order.roleSet && order.specTab >= 0 && order.specTab != protTab && !temporary)
    {
        order.role = classId == ClassWarrior ? 4 /*RoleDps*/ : (order.specTab == 0 ? 2 /*RoleHealer*/ : 4 /*RoleDps*/);
        order.lasting = true;
        order.roleSet = true;
    }
    // A lasting role order that names no tab also drops a stored tab another role plays: an owner's dps or healer order on a protection tab,
    // a tank order on a retribution tab, a healer order on a retribution tab. The role is the newer order, so the role's own tree plays; the
    // tab is cleared, not written (a role word never re-spends the talents). A tab of another tree the same role plays (fury for damage) stays.
    // Only warriors and paladins reach here: their trees each play one role.
    if (protTab >= 0 && order.roleSet && order.lasting && order.specTab == -2 && order.role != 0 && order.storedSpecTab >= 0)
    {
        std::uint8_t const tabRole = classId == ClassWarrior
            ? (order.storedSpecTab == 2 ? 1 /*RoleTank*/ : 4 /*RoleDps*/)
            : (order.storedSpecTab == 0 ? 2 /*RoleHealer*/ : (order.storedSpecTab == 1 ? 1 /*RoleTank*/ : 4 /*RoleDps*/));
        if (tabRole != order.role)
            order.specTab = -1;
    }
    // A lasting role release (`none` / `clear`) is the newer order too: the bot goes back to its own spec and talents, so a tab an
    // earlier role or spec order pinned goes with the role. The kit and the group role read a forced tab before the talents, so a
    // protection pin alone would keep the bot the tank the release took away. A release names no tree (its tab is cleared, not
    // written, so the talents pick it); a temporary release (lasting false) leaves the owner's spec alone.
    if (order.roleSet && order.lasting && order.role == 0 && order.specTab == -2)
        order.specTab = -1;
    return order;
}

// Whether a `.tb spec` / `.bot role <spec>` write must be refused for now (issue #1029, follow-up #5): a spec tab 0..2 or a clear (-1)
// writes the kit the bot plays. A bot whose role a dungeon run, the dungeon finder or a group fill holds for a while keeps that role's
// kit, so a spec order on it is refused until the holder ends it. The same goes for a bot whose forced role is a temporary one (the
// active role differs from its lasting role): the old rule. A write that sets a role is not this guard's (it is that holder's own
// install or release), and a tab -2 (untouched) is never refused. `heldByFeature` answers whether a run, a fill or a crew holds the bot
// now, including the case where the holder and the lasting role agree (a run's tank whose own lasting role is already tank).
inline bool SpecWriteRefused(bool roleSet, int specTab, std::uint8_t activeRole, std::uint8_t lastingRole, bool heldByFeature)
{
    return !roleSet && specTab >= -1 && (heldByFeature || (activeRole != 0 && activeRole != lastingRole));
}

inline int ResolveKitSpecTab(unsigned classId, std::uint32_t level, int forcedSpecTab, std::uint8_t effectiveRole, int tab0, int tab1, int tab2,
                             bool roleIsOrdered = true)
{
    int const tab = PickSpecTab(classId, level, forcedSpecTab, tab0, tab1, tab2);
    // A forced spec wins, except that a forced tank tree gives way to a non-tank role the bot's owner ordered (`roleIsOrdered`: the role
    // is the bot's lasting one, SliceHybridPolicy.h RoleIsOwnOrder): the order names the role, and the tank kits cast Righteous Fury /
    // hold threat, which a dps or healer order does not want (issue #1029: a protection hire ordered `.tb role <bot> dps` kept its
    // protection kit and recast the aura). A role a run, the dungeon finder or a group fill holds for a while leaves the forced tab alone,
    // so a protection tank demoted for one run keeps its tank kit, and the gear resolver (`GetKitSpecTab`) applies the same rule. A role
    // that still holds the tank bit, or none, keeps the forced tab.
    if (forcedSpecTab >= 0 && forcedSpecTab <= 2)
    {
        bool const forcedTankTree = forcedSpecTab == ProtectionTreeTab(classId);
        if (forcedTankTree && roleIsOrdered && (effectiveRole & 1 /*RoleTank*/) == 0)
        {
            if (effectiveRole & 4 /*RoleDps*/)
                return classId == ClassWarrior ? 0 : 2;                 // arms / retribution
            if (effectiveRole & 2 /*RoleHealer*/)
                return classId == ClassPaladin ? 0 : forcedSpecTab;     // holy
        }
        return forcedSpecTab;
    }

    // One tanking tree per class: a forced tank plays it even with talent
    // points still in a damage tree, so the group that reads the bot as the
    // tank gets a kit that can hold the mobs.
    if (effectiveRole == 1 /*RoleTank*/)
    {
        if (classId == ClassWarrior) return 2;
        if (classId == ClassPaladin) return 1;
        if (classId == ClassDruid) return 1;
    }
    else if (effectiveRole & 1 /*RoleTank*/)
    {
        return tab;
    }
    // One healing tree per class (priests split theirs over two): a forced
    // healer is geared as a healer even with the points still in a damage
    // tree, which is what `.tb role <bot> healer` on a retribution paladin
    // has to do without paying for a respec.
    else if (effectiveRole & 2 /*RoleHealer*/)
    {
        if (classId == ClassPaladin) return 0;  // holy
        if (classId == ClassDruid) return 2;    // restoration
        if (classId == ClassShaman) return 2;   // restoration
        // A priest heals from two trees: keep the spent one, but never let
        // shadow points (or a healer|damage bitmask) fall through to Shadow.
        if (classId == ClassPriest) return tab == 2 ? 1 : tab;
    }
    // A damage role names the class's single damage tree; the classes with
    // several keep the spent one. Protection is never a damage kit.
    else if (effectiveRole & 4 /*RoleDps*/)
    {
        if (classId == ClassWarrior && tab == 2) return 0;  // arms
        if (classId == ClassPaladin) return 2;              // retribution
        if (classId == ClassPriest) return 2;               // shadow
    }
    return tab;
}

inline std::uint8_t DefaultSpecRole(unsigned classId, std::uint32_t level, int specTab)
{
    switch (classId)
    {
        case ClassWarrior:
            return specTab == 2 ? 1 /*RoleTank*/ : 4 /*RoleDps*/;
        case ClassPaladin:
            return specTab == 0 ? 2 /*RoleHealer*/ : (specTab == 1 ? 1 /*RoleTank*/ : 4 /*RoleDps*/);
        case ClassPriest:
            return specTab == 2 ? 4 /*RoleDps*/ : 2 /*RoleHealer*/;
        case ClassShaman:
            return specTab == 2 ? 2 /*RoleHealer*/ : 4 /*RoleDps*/;
        case ClassDruid:
            if (level < 10)
                return 4 /*RoleDps*/;
            return specTab == 2 ? 2 /*RoleHealer*/ : 4 /*RoleDps*/;
        default:
            return 4 /*RoleDps*/;
    }
}

inline char const* SpecTabName(unsigned classId, int tab)
{
    if (tab < 0 || tab > 2)
        return "auto";
    switch (classId)
    {
        case ClassWarrior: return tab == 0 ? "arms" : (tab == 1 ? "fury" : "protection");
        case ClassPaladin: return tab == 0 ? "holy" : (tab == 1 ? "protection" : "retribution");
        case ClassHunter:  return tab == 0 ? "beast mastery" : (tab == 1 ? "marksmanship" : "survival");
        case ClassRogue:   return tab == 0 ? "assassination" : (tab == 1 ? "combat" : "subtlety");
        case ClassPriest:  return tab == 0 ? "discipline" : (tab == 1 ? "holy" : "shadow");
        case ClassShaman:  return tab == 0 ? "elemental" : (tab == 1 ? "enhancement" : "restoration");
        case ClassMage:    return tab == 0 ? "arcane" : (tab == 1 ? "fire" : "frost");
        case ClassWarlock: return tab == 0 ? "affliction" : (tab == 1 ? "demonology" : "destruction");
        case ClassDruid:   return tab == 0 ? "balance" : (tab == 1 ? "feral" : "restoration");
        default:           return "unknown";
    }
}

inline bool ParseSpecArg(unsigned classId, std::string_view lowerWord, int& outTab)
{
    if (lowerWord == "none" || lowerWord == "auto" || lowerWord == "clear")
    {
        outTab = -1;
        return true;
    }
    if (lowerWord == "0") { outTab = 0; return true; }
    if (lowerWord == "1") { outTab = 1; return true; }
    if (lowerWord == "2") { outTab = 2; return true; }

    switch (classId)
    {
        case ClassWarrior:
            if (lowerWord == "arms") { outTab = 0; return true; }
            if (lowerWord == "fury") { outTab = 1; return true; }
            if (lowerWord == "protection" || lowerWord == "prot") { outTab = 2; return true; }
            return false;
        case ClassPaladin:
            if (lowerWord == "holy") { outTab = 0; return true; }
            if (lowerWord == "protection" || lowerWord == "prot") { outTab = 1; return true; }
            if (lowerWord == "retribution" || lowerWord == "ret") { outTab = 2; return true; }
            return false;
        case ClassHunter:
            if (lowerWord == "beast_mastery" || lowerWord == "beastmastery" || lowerWord == "bm") { outTab = 0; return true; }
            if (lowerWord == "marksmanship" || lowerWord == "mm") { outTab = 1; return true; }
            if (lowerWord == "survival" || lowerWord == "surv") { outTab = 2; return true; }
            return false;
        case ClassRogue:
            if (lowerWord == "assassination" || lowerWord == "assa" || lowerWord == "mut") { outTab = 0; return true; }
            if (lowerWord == "combat") { outTab = 1; return true; }
            if (lowerWord == "subtlety" || lowerWord == "sub") { outTab = 2; return true; }
            return false;
        case ClassPriest:
            if (lowerWord == "discipline" || lowerWord == "disc") { outTab = 0; return true; }
            if (lowerWord == "holy") { outTab = 1; return true; }
            if (lowerWord == "shadow") { outTab = 2; return true; }
            return false;
        case ClassShaman:
            if (lowerWord == "elemental" || lowerWord == "ele") { outTab = 0; return true; }
            if (lowerWord == "enhancement" || lowerWord == "enh") { outTab = 1; return true; }
            if (lowerWord == "restoration" || lowerWord == "resto") { outTab = 2; return true; }
            return false;
        case ClassMage:
            if (lowerWord == "arcane") { outTab = 0; return true; }
            if (lowerWord == "fire") { outTab = 1; return true; }
            if (lowerWord == "frost") { outTab = 2; return true; }
            return false;
        case ClassWarlock:
            if (lowerWord == "affliction" || lowerWord == "aff") { outTab = 0; return true; }
            if (lowerWord == "demonology" || lowerWord == "demo") { outTab = 1; return true; }
            if (lowerWord == "destruction" || lowerWord == "destro") { outTab = 2; return true; }
            return false;
        case ClassDruid:
            if (lowerWord == "balance" || lowerWord == "boomkin") { outTab = 0; return true; }
            if (lowerWord == "feral" || lowerWord == "cat" || lowerWord == "bear") { outTab = 1; return true; }
            if (lowerWord == "restoration" || lowerWord == "resto") { outTab = 2; return true; }
            return false;
        default:
            return false;
    }
}
}
}
}
