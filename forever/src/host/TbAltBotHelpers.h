// ForeverCore side of the both-core helpers of wide pass 2 (branch port/wide-pass-2). Owned by that pass: no other package edits
// this file. Turtle side: ai/cmangos-compat-w2.h (same names and signatures). Both are found through ai/playerbot/TbCompatW2.h
// (__has_include), so the two shared shim headers stay untouched. Notes: forever/docs/WIDE-PASS-R2-NOTES.md.
#pragma once

// =====================================================================================================================
// Family 1: names. Turtle's name for a constant ForeverCore spells another way, same number, same meaning. The macros are only
// seen by the files that include the wrapper header. Every row is verified by forever/tools/w2_names.py against both cores.
// =====================================================================================================================

// =====================================================================================================================
// Family 2: server settings. Turtle `sWorld.getConfig(KEY)` is one overloaded member per value type (uint32, int32, bool, float);
// ForeverCore keeps four separate stores (getIntConfig, getBoolConfig, getFloatConfig, and the rates behind getRate). One helper
// per Turtle value type; the key is passed as the Turtle name, which resolves on ForeverCore to one of:
//   1. the core's own enumerator of the same setting (the CONFIG_* macros of forever-compat-shim.h:265-282, plus the rate macros
//      below): the helper reads the core's value, so the bot sees what the operator set in worldserver.conf;
//   2. a key of this file's enums (TbW2U32Key, TbW2BoolKey, TbW2FloatKey) for a setting ForeverCore does not have: the helper returns
//      the Turtle default (the second argument of setConfig in the Turtle World.cpp, cited per key) and logs it once. Never a value
//      of our own. "Rate.Talent" is the one exception that has a ForeverCore spelling as a config-file key and not as a World
//      member: TraitMgr.cpp:95-105 reads it with sConfigMgr->GetFloatDefault, same meaning (talent points per level times it).
// The per-key table (Turtle key and default, ForeverCore enumerator, its default, file:line) is in WIDE-PASS-R2-NOTES.md.
// =====================================================================================================================
#include <atomic>

// Settings ForeverCore has no member for. The enumerator is the Turtle name; the helper below returns the Turtle default.
enum TbW2U32Key : uint32
{
    CONFIG_UINT32_AUCTION_DEPOSIT_MIN,              // Turtle World.cpp:1007 "Auction.Deposit.Min", default 0 (a floor on the deposit, in copper)
    CONFIG_UINT32_ACCOUNT_CONCURRENT_AUCTION_LIMIT, // Turtle World.cpp:1008 "Auction.AccountConcurrentLimit", default 0 (0 = no limit)
    CONFIG_UINT32_AV_MIN_PLAYERS_IN_QUEUE,          // Turtle World.cpp:1236 "Alterac.MinPlayersInQueue", default 0
    TBW2_U32_KEYS
};
enum TbW2BoolKey : uint32
{
    CONFIG_BOOL_ALLOW_TWO_SIDE_ACCOUNTS,            // Turtle World.cpp:1072 "AllowTwoSide.Accounts", default false
    TBW2_BOOL_KEYS
};
enum TbW2FloatKey : uint32
{
    CONFIG_FLOAT_RATE_XP_KILL_ELITE,                // Turtle World.cpp:978 "Rate.XP.Kill.Elite", default 1.0 (ForeverCore has one kill rate, Rate.XP.Kill)
    CONFIG_FLOAT_RATE_TALENT,                       // Turtle World.cpp:1015 "Rate.Talent", default 1.0; ForeverCore: the config key, TraitMgr.cpp:105
    TBW2_FLOAT_KEYS
};

namespace tbw2
{
// True the first time a bit is seen; the log line is printed once per key and per process.
inline bool FirstTime(std::atomic<uint32>& seen, uint32 key)
{
    return !(seen.fetch_or(1u << key) & (1u << key));
}
inline void NoteDefault(char const* turtleKey, char const* turtleValue)
{
    // Through the core logger directly, as CmangosLogProxy does (forever-compat-shim.h:495): the shim renames `sLog`, which TC_LOG_WARN
    // expands, so the macro does not compile in a file that includes the shim.
    Log::instance()->OutMessage("server.loading", LOG_LEVEL_WARN, "{}", std::string("TortoiseBots: server setting ") + turtleKey +
        " has no ForeverCore equivalent; the bot uses the fallback value " + turtleValue);
}
}

inline uint32 WorldU32ConfigW2(WorldIntConfigs key) { return sWorld->getIntConfig(key); }
inline uint32 WorldU32ConfigW2(TbW2U32Key key)
{
    static std::atomic<uint32> seen{0};
    char const* name = "?";
    switch (key)
    {
        case CONFIG_UINT32_AUCTION_DEPOSIT_MIN:              name = "Auction.Deposit.Min"; break;
        case CONFIG_UINT32_ACCOUNT_CONCURRENT_AUCTION_LIMIT: name = "Auction.AccountConcurrentLimit"; break;
        case CONFIG_UINT32_AV_MIN_PLAYERS_IN_QUEUE:          name = "Alterac.MinPlayersInQueue"; break;
        default: break;
    }
    if (tbw2::FirstTime(seen, key))
        tbw2::NoteDefault(name, "0");
    return 0;   // all three Turtle defaults are 0
}

// The Turtle int32 store. ForeverCore keeps every integer setting as uint32; Quests.LowLevelHideDiff is the one int32 key read
// (default 4, World.cpp:855), so the value is read back as signed, as the Turtle getter returns it.
inline int32 WorldI32ConfigW2(WorldIntConfigs key) { return int32(sWorld->getIntConfig(key)); }

inline bool WorldBoolConfigW2(WorldBoolConfigs key) { return sWorld->getBoolConfig(key); }
inline bool WorldBoolConfigW2(TbW2BoolKey key)
{
    static std::atomic<uint32> seen{0};
    if (tbw2::FirstTime(seen, key))
        tbw2::NoteDefault("AllowTwoSide.Accounts", "false");
    return false;   // the Turtle default
}

inline float WorldFloatConfigW2(WorldFloatConfigs key) { return sWorld->getFloatConfig(key); }
inline float WorldFloatConfigW2(Rates key) { return sWorld->getRate(key); }
inline float WorldFloatConfigW2(TbW2FloatKey key)
{
    switch (key)
    {
        case CONFIG_FLOAT_RATE_TALENT:
            return sConfigMgr->GetFloatDefault("Rate.Talent", 1.0f);   // TraitMgr.cpp:105, default 1 (worldserver.conf.dist:2758)
        default:
            break;
    }
    static std::atomic<uint32> seen{0};
    if (tbw2::FirstTime(seen, key))
        tbw2::NoteDefault("Rate.XP.Kill.Elite", "1");
    return 1.0f;   // the Turtle default of Rate.XP.Kill.Elite
}

// =====================================================================================================================
// Family 3: a group's id as an in-memory identity. T `Group::GetId()` is the groups-table id (persisted, reused across restarts);
// F has no such member. F's group guid (Group.h:312 GetGUID(), HighGuid::Party, set in Group.cpp:151 and :225 from
// GroupMgr::GenerateGroupId, GroupMgr.cpp:91-98: starts at 1, counts up, never reused in a process, not stored) is the same kind of
// number for the lifetime of the session: one per live group, unique, non-zero. Offered ONLY to sites that compare it, keep it in a
// struct or use it as a map key and never write it to a database, a text, a log or a packet; the dashboard JSON and the telemetry
// keep the sites that do (not rewritten). The counter round-trips through GroupMgr::GetGroupByGUID(ObjectGuid::Create<HighGuid::Party>(id))
// (GroupMgr.cpp:124, GroupStore keyed by the counter), the lookup a later `GetGroupById` helper needs.
// =====================================================================================================================
inline uint32 GroupIdW2(Group const* group) { return uint32(group->GetGUID().GetCounter()); }

// =====================================================================================================================
// Family 4: one component of a spawn record's position. T: CreatureData and GameObjectData hold `WorldLocation position`
// (Creature.h:286) and the sites read one field of it. F: the record is a SpawnData (Maps/SpawnData.h:132-149): the map is
// SpawnMetadata::mapId (:121), the point `Position spawnPoint` (:136) read through GetPositionX/Y/Z and GetOrientation. These
// answer the sites that read one number of the record. The map id is the fifth component the same sites read
// (`position.mapId`).
// =====================================================================================================================
inline uint32 SpawnMapIdW2(SpawnData const& data) { return data.mapId; }
inline float SpawnXW2(SpawnData const& data) { return data.spawnPoint.GetPositionX(); }
inline float SpawnYW2(SpawnData const& data) { return data.spawnPoint.GetPositionY(); }
inline float SpawnZW2(SpawnData const& data) { return data.spawnPoint.GetPositionZ(); }
inline float SpawnOW2(SpawnData const& data) { return data.spawnPoint.GetOrientation(); }
