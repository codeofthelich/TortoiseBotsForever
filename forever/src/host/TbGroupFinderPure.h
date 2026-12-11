// The Classic Group Finder decisions, with no core type and no engine header, so
// forever/tools/test_group_finder_policy.cpp runs them standalone.
//
// The client sends an activity id shifted left by 8 bits in a listing and plain in a search; the core matches both forms.
// This table is the module's own: the core's LFGDungeons DB2 carries no Group Finder activity id and no level band. A
// dungeon is filled to five (the fill's 1/1/3 shape); bot-led listings are made for five-player dungeons only, while the
// raid rows still tell the player's own listing which map and band it named.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace TortoiseBots
{
namespace groupfinder
{
enum class ActivityKind : std::uint8_t
{
    Dungeon,
    Raid,
};

struct Activity
{
    std::uint32_t id = 0;          // the client's Group Finder activity id (plain)
    std::uint32_t mapId = 0;       // the instance map the module's plans and entrances use
    std::uint8_t minLevel = 0;
    std::uint8_t maxLevel = 0;
    std::uint8_t size = 5;         // a party holds five; raids carry their raid size
    ActivityKind kind = ActivityKind::Dungeon;
    char const* name = "";
};

// The activities of the 1.60 client (contrib/discord_bot/group_finder_activities.json) that are on ForeverCore. The level
// band is the recommended level range the Group Finder shows. Every dungeon map is one the module's plans and dungeon
// entrance data know.
inline constexpr Activity kActivities[] =
{
    { 796, 43, 17, 24, 5, ActivityKind::Dungeon, "Wailing Caverns" },
    { 797, 289, 55, 60, 5, ActivityKind::Dungeon, "Scholomance" },
    { 798, 389, 13, 18, 5, ActivityKind::Dungeon, "Ragefire Chasm" },
    { 799, 36, 17, 26, 5, ActivityKind::Dungeon, "The Deadmines" },
    { 800, 33, 22, 30, 5, ActivityKind::Dungeon, "Shadowfang Keep" },
    { 801, 48, 20, 27, 5, ActivityKind::Dungeon, "Blackfathom Deeps" },
    { 802, 34, 22, 30, 5, ActivityKind::Dungeon, "The Stockade" },
    { 803, 90, 24, 34, 5, ActivityKind::Dungeon, "Gnomeregan" },
    { 804, 47, 25, 35, 5, ActivityKind::Dungeon, "Razorfen Kraul" },
    { 805, 189, 26, 36, 5, ActivityKind::Dungeon, "Scarlet Monastery - Graveyard" },
    { 806, 129, 33, 43, 5, ActivityKind::Dungeon, "Razorfen Downs" },
    { 807, 70, 35, 45, 5, ActivityKind::Dungeon, "Uldaman" },
    { 808, 209, 40, 50, 5, ActivityKind::Dungeon, "Zul'Farrak" },
    { 809, 349, 42, 52, 5, ActivityKind::Dungeon, "Maraudon" },
    { 810, 109, 45, 55, 5, ActivityKind::Dungeon, "Sunken Temple" },
    { 811, 230, 48, 58, 5, ActivityKind::Dungeon, "Blackrock Depths" },
    { 812, 229, 50, 60, 5, ActivityKind::Dungeon, "Lower Blackrock Spire" },
    { 813, 429, 54, 60, 5, ActivityKind::Dungeon, "Dire Maul (East)" },
    { 814, 429, 54, 60, 5, ActivityKind::Dungeon, "Dire Maul (West)" },
    { 815, 429, 54, 60, 5, ActivityKind::Dungeon, "Dire Maul (North)" },
    { 816, 329, 55, 60, 5, ActivityKind::Dungeon, "Stratholme (Main Gate)" },
    { 827, 189, 32, 42, 5, ActivityKind::Dungeon, "Scarlet Monastery - Armory" },
    { 828, 189, 34, 45, 5, ActivityKind::Dungeon, "Scarlet Monastery - Cathedral" },
    { 829, 189, 29, 39, 5, ActivityKind::Dungeon, "Scarlet Monastery - Library" },
    { 836, 309, 60, 60, 20, ActivityKind::Raid, "Zul'Gurub" },
    { 837, 229, 55, 60, 10, ActivityKind::Raid, "Upper Blackrock Spire" },
    { 838, 249, 60, 60, 40, ActivityKind::Raid, "Onyxia's Lair" },
    { 839, 409, 60, 60, 40, ActivityKind::Raid, "Molten Core" },
    { 840, 469, 60, 60, 40, ActivityKind::Raid, "Blackwing Lair" },
    { 841, 533, 60, 60, 40, ActivityKind::Raid, "Naxxramas" },
    { 842, 509, 60, 60, 20, ActivityKind::Raid, "Ruins of Ahn'Qiraj" },
    { 843, 531, 60, 60, 40, ActivityKind::Raid, "Temple of Ahn'Qiraj" },
    { 1603, 329, 55, 60, 5, ActivityKind::Dungeon, "Stratholme (Service Gate)" },
    { 1604, 48, 20, 27, 5, ActivityKind::Dungeon, "Blackfathom Deeps" },
    { 1605, 90, 24, 34, 5, ActivityKind::Dungeon, "Gnomeregan" },
    { 1606, 109, 45, 55, 5, ActivityKind::Dungeon, "Sunken Temple" },
};

inline Activity const* FindActivity(std::uint32_t id)
{
    for (Activity const& activity : kActivities)
        if (activity.id == id)
            return &activity;
    return nullptr;
}

// A listing carries the id shifted left by 8 bits; a search carries it plain. Either form finds its row.
inline Activity const* FindListedActivity(std::uint32_t idOrShifted)
{
    if (Activity const* activity = FindActivity(idOrShifted))
        return activity;
    return idOrShifted > 0xFF ? FindActivity(idOrShifted >> 8) : nullptr;
}

// The activity id a listing carries (the client's shifted form).
inline std::uint32_t ListedActivityId(Activity const& activity)
{
    return activity.id << 8;
}

inline bool LevelInBand(Activity const& activity, std::uint32_t level)
{
    return level >= activity.minLevel && level <= activity.maxLevel;
}

// The five-player dungeon on `mapId` with the lowest floor (`minLevel`), the level of the map's lowest mobs; ties take
// the lowest activity id so two calls always agree. nullptr when the map has no five-player dungeon (a raid, or no row).
inline Activity const* LowestDungeon(std::uint32_t mapId)
{
    Activity const* best = nullptr;
    for (Activity const& activity : kActivities)
    {
        if (activity.kind != ActivityKind::Dungeon || activity.size != 5 || activity.mapId != mapId)
            continue;
        if (!best || activity.minLevel < best->minLevel ||
            (activity.minLevel == best->minLevel && activity.id < best->id))
            best = &activity;
    }
    return best;
}

// The floor of the five-player dungeons on `mapId` (LowestDungeon's minLevel); 0 = none. #1079: the player-led start
// warns a member more than 12 levels above it (Classic.DungeonCarryXpBlock denies the party its kill XP there).
inline std::uint32_t LowestDungeonFloor(std::uint32_t mapId)
{
    Activity const* lowest = LowestDungeon(mapId);
    return lowest ? lowest->minLevel : 0;
}

// The five-player dungeon on `mapId` with the highest band top, the level of the map's highest mobs; ties take the
// lowest activity id so two calls always agree. nullptr when the map has no five-player dungeon (a raid, or no row).
inline Activity const* HighestDungeon(std::uint32_t mapId)
{
    Activity const* best = nullptr;
    for (Activity const& activity : kActivities)
    {
        if (activity.kind != ActivityKind::Dungeon || activity.size != 5 || activity.mapId != mapId)
            continue;
        if (!best || activity.maxLevel > best->maxLevel ||
            (activity.maxLevel == best->maxLevel && activity.id < best->id))
            best = &activity;
    }
    return best;
}

// The highest mob level of the five-player dungeons on `mapId` (HighestDungeon's maxLevel); 0 = none. #1079: only a
// player more than 12 levels above it earns no kill XP anywhere in the dungeon, so only then may a fill drop its cap.
inline std::uint32_t HighestDungeonCeiling(std::uint32_t mapId)
{
    Activity const* highest = HighestDungeon(mapId);
    return highest ? highest->maxLevel : 0;
}

// The lowest floor among the five-player dungeons whose band holds `level`. A bot-led listing carries every such dungeon,
// so its crew must fit the lowest of their floors (#1079: a bot above one dungeon's line would deny that party its kill
// XP). 0 = no five-player dungeon holds the level.
inline std::uint32_t LowestInBandDungeonFloor(std::uint32_t level)
{
    std::uint32_t floor = 0;
    for (Activity const& activity : kActivities)
        if (activity.kind == ActivityKind::Dungeon && activity.size == 5 && LevelInBand(activity, level) &&
            (floor == 0 || activity.minLevel < floor))
            floor = activity.minLevel;
    return floor;
}

// The five-player dungeon a player of that level may be listed for: the highest band that holds the level, then the
// lowest activity id so two calls always agree. Raids are not filled or listed by bots: a party holds five.
inline Activity const* DungeonForLevel(std::uint32_t level)
{
    Activity const* best = nullptr;
    for (Activity const& activity : kActivities)
    {
        if (activity.kind != ActivityKind::Dungeon || activity.size != 5 || !LevelInBand(activity, level))
            continue;
        if (!best || activity.minLevel > best->minLevel ||
            (activity.minLevel == best->minLevel && activity.id < best->id))
            best = &activity;
    }
    return best;
}

// The engine role bits (host/TbLfgFillPure.h). Do not include that header here: the live side uses both namespaces and
// the test of this table stays free of the fill's types.
inline std::uint8_t RoleOfSpecializationRole(std::int8_t role)
{
    if (role == 0)              // ChrSpecializationRole::Tank
        return 0x01;
    if (role == 1)              // ChrSpecializationRole::Healer
        return 0x02;
    return 0x04;                // Dps, and a missing specialization
}

// The four bots a listed crew brings: one tank, one healer and two damage. The player takes the fifth seat, whatever
// role the player plays.
inline constexpr std::uint8_t kCrewRoles[] = { 0x01, 0x02, 0x04, 0x04 };

// A listing's fill timer. It starts when the player posts the listing, is cancelled when the listing comes down, and
// fires once the delay has passed so real players who apply meanwhile are in the group first.
struct FillTimer
{
    std::uint32_t elapsedMs = 0;
    std::uint32_t delayMs = 15000;
    bool armed = false;
};

inline void ArmTimer(FillTimer& timer, std::uint32_t delayMs)
{
    timer.elapsedMs = 0;
    timer.delayMs = delayMs;
    timer.armed = true;
}

inline void CancelTimer(FillTimer& timer)
{
    timer.armed = false;
}

inline void AdvanceTimer(FillTimer& timer, std::uint32_t diffMs)
{
    if (timer.armed)
        timer.elapsedMs += diffMs;
}

inline bool TimerDue(FillTimer const& timer)
{
    return timer.armed && timer.elapsedMs >= timer.delayMs;
}

// How many more bot-led groups may be listed for one faction under the bound.
inline std::uint32_t ListingRoom(std::uint32_t current, std::uint32_t bound)
{
    return current < bound ? bound - current : 0;
}

// #1029 f3: the roster members that left a taken-over group (not a member of the tracked group any more). Group membership survives a
// teleport or a map change, so a bot still in the group keeps its hold while it moves; one kicked or gone to another party is out.
template <class G, class InGroup>
inline std::vector<G> DepartedMembers(std::vector<G> const& members, InGroup inGroup)
{
    std::vector<G> out;
    for (G const& m : members)
        if (!inGroup(m))
            out.push_back(m);
    return out;
}

enum class JoinRefusal : std::uint8_t
{
    None,
    NotOwned,          // not a group the module listed
    Stale,             // the listing was taken down, or its leader no longer leads the group
    NoApplicant,
    ApplicantGrouped,  // the core refuses a second party too
    WrongFaction,
    OutOfLevel,
    Full,
};

inline char const* JoinRefusalCode(JoinRefusal refusal)
{
    switch (refusal)
    {
        case JoinRefusal::None: return "ok";
        case JoinRefusal::NotOwned: return "not-owned";
        case JoinRefusal::Stale: return "stale";
        case JoinRefusal::NoApplicant: return "no-applicant";
        case JoinRefusal::ApplicantGrouped: return "applicant-grouped";
        case JoinRefusal::WrongFaction: return "wrong-faction";
        case JoinRefusal::OutOfLevel: return "out-of-level";
        case JoinRefusal::Full: return "full";
    }
    return "unknown";
}

// What the join hook reads before it lets a player into a bot-led group.
struct JoinFacts
{
    bool moduleOwned = false;     // the leader is one this module listed
    bool listingLive = false;
    bool leaderInGroup = false;
    bool applicantOnline = false;
    bool applicantInWorld = false;
    bool applicantIsPlayer = false;
    bool applicantGrouped = false;
    bool sameFaction = false;
    std::uint32_t applicantLevel = 0;
    std::uint8_t minLevel = 0;
    std::uint8_t maxLevel = 0;
    std::size_t members = 0;
    std::uint8_t size = 5;
};

inline JoinRefusal JoinRefusalFor(JoinFacts const& facts)
{
    if (!facts.moduleOwned)
        return JoinRefusal::NotOwned;
    if (!facts.listingLive || !facts.leaderInGroup)
        return JoinRefusal::Stale;
    if (!facts.applicantOnline || !facts.applicantInWorld || !facts.applicantIsPlayer)
        return JoinRefusal::NoApplicant;
    if (facts.applicantGrouped)
        return JoinRefusal::ApplicantGrouped;
    if (!facts.sameFaction)
        return JoinRefusal::WrongFaction;
    if (facts.applicantLevel < facts.minLevel || facts.applicantLevel > facts.maxLevel)
        return JoinRefusal::OutOfLevel;
    if (facts.members >= facts.size)
        return JoinRefusal::Full;
    return JoinRefusal::None;
}
} // namespace groupfinder
} // namespace TortoiseBots
