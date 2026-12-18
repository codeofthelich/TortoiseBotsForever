// The decisions of the Group Finder fill, with no core type and no engine header, so
// forever/tools/test_lfg_fill_policy.cpp runs them standalone.
//
// The fill takes free host bots one at a time and groups them with the player who waits, until the party has the
// composition the core's own finder asks for: 1 tank, 1 healer, 3 damage (DungeonFinding/LFG.h:28-33). The player's
// declared role takes one of those slots. A five-player fill is an XP run, so a bot more than 12 levels above the mobs
// is never taken (`CarryXpSpreadOk`, Forever's Classic.DungeonCarryXpBlock), unless the player is already more than 12
// levels above the dungeon's highest mobs and the party has no kill XP left to keep (`EffectiveXpFloor`). The
// eligibility list: in the world, a free bot, ungrouped, not in a
// battleground or its queue, not teleporting, not on a taxi, not in combat, alive, level 10 or more, or the player's own
// bot, which keeps its master. `IsFreeBot` is the hold against taking a bot that is already commanded or grouped
// (BotMgr::BindMaster clears free, TbBotMgr.cpp:493-506).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace lfgfill
{
// The engine's role bits (ai/playerbot/ChatHelper.h:16-19 BOT_ROLE_*): what `.tb role` stores and the kit builder reads.
enum RoleBit : std::uint8_t
{
    RoleNone = 0x00,
    RoleTank = 0x01,
    RoleHealer = 0x02,
    RoleDps = 0x04,
};

// tank, healer (heal) or dps (damage); RoleNone for anything else.
inline std::uint8_t RoleOf(std::string_view word)
{
    if (word == "tank")
        return RoleTank;
    if (word == "healer" || word == "heal")
        return RoleHealer;
    if (word == "dps" || word == "damage")
        return RoleDps;
    return RoleNone;
}

inline char const* RoleName(std::uint8_t role)
{
    switch (role)
    {
        case RoleTank: return "tank";
        case RoleHealer: return "healer";
        case RoleDps: return "dps";
        default: return "none";
    }
}

// The core's group role bits (DungeonFinding/LFG.h:39-45), which the engine's role resolver reads through
// Group::GetLfgRoles (forever/src/slice/SliceAiFactory.cpp:239-250). The two layers use different numbers.
inline constexpr std::uint8_t CoreRoleLeader = 0x01;
inline constexpr std::uint8_t CoreRoleTank = 0x02;
inline constexpr std::uint8_t CoreRoleHealer = 0x04;
inline constexpr std::uint8_t CoreRoleDamage = 0x08;

inline std::uint8_t CoreRoleBits(std::uint8_t engineRole)
{
    switch (engineRole)
    {
        case RoleTank: return CoreRoleTank;
        case RoleHealer: return CoreRoleHealer;
        case RoleDps: return CoreRoleDamage;
        default: return 0;
    }
}

inline std::uint8_t EngineRoleOfCore(std::uint8_t coreRole)
{
    if (coreRole & CoreRoleTank)
        return RoleTank;
    if (coreRole & CoreRoleHealer)
        return RoleHealer;
    if (coreRole & CoreRoleDamage)
        return RoleDps;
    return RoleNone;
}

inline constexpr std::uint8_t CoreRoleValidMask = CoreRoleLeader | CoreRoleTank | CoreRoleHealer | CoreRoleDamage;

inline bool ValidCoreRoleBits(std::uint8_t bits)
{
    return (bits & ~CoreRoleValidMask) == 0;
}

// The sources of a player's role, in the order the Group Finder fill reads them: the role picked in the Group Finder
// (window/listing/queue), the party role (`Group::GetLfgRoles`), the remembered role from `CMSG_SET_ROLE` (which the
// core drops for a solo player), the primary specialization, then damage. All role fields are engine role bits.
struct RoleSources
{
    std::uint8_t lfg = RoleNone;
    std::uint8_t group = RoleNone;
    std::uint8_t remembered = RoleNone;
    std::uint8_t spec = RoleNone;
};

inline std::uint8_t ResolveRole(RoleSources const& sources)
{
    if (sources.lfg != RoleNone)
        return sources.lfg;
    if (sources.group != RoleNone)
        return sources.group;
    if (sources.remembered != RoleNone)
        return sources.remembered;
    if (sources.spec != RoleNone)
        return sources.spec;
    return RoleDps;
}

// The classes a role can be forced on. Tank: the classes of the slice's tank kits (slice/SliceHybridPolicy.h:30-33:
// warrior, druid bear, protection paladin). Healer: the classes of its healer kits (SliceAiFactory.cpp ClassCanHeal:
// priest, shaman, paladin, druid). Damage: every class.
inline bool ClassTakesTankKit(unsigned classId)
{
    return classId == 1 /*warrior*/ || classId == 2 /*paladin*/ || classId == 11 /*druid*/;
}

inline bool ClassTakesHealKit(unsigned classId)
{
    return classId == 2 /*paladin*/ || classId == 5 /*priest*/ || classId == 7 /*shaman*/ || classId == 11 /*druid*/;
}

inline bool ClassFillsRole(unsigned classId, std::uint8_t role)
{
    switch (role)
    {
        case RoleTank: return ClassTakesTankKit(classId);
        case RoleHealer: return ClassTakesHealKit(classId);
        case RoleDps: return true;
        default: return false;
    }
}

// One bot as a role poll reads it. `forcedRole` is the bot's own lasting order (`.tb role` / a player order), engine
// bit; `naturalRoles` is ai::BotRoles from h3::BotNaturalRoles / AiFactory::GetPlayerRoles; `heldByHumans` is the
// engine role mask of the real players already in the party.
struct RolePollFacts
{
    std::uint8_t forcedRole = RoleNone;
    std::uint8_t naturalRoles = 0;
    unsigned classId = 0;
    std::uint8_t heldByHumans = 0;
};

// Tank and healer are the party's single seats; damage has three, so a human dealing damage does not stop a bot
// from dealing damage.
inline bool HeldByHuman(std::uint8_t heldByHumans, std::uint8_t role)
{
    return (role == RoleTank || role == RoleHealer) && (heldByHumans & role) != 0;
}

// A bot's answer to a role poll: its own forced role, else its natural role, else another role its class can fill
// when a human already holds its tank or healer seat, else damage.
inline std::uint8_t PickRoleForPoll(RolePollFacts const& facts)
{
    if (facts.forcedRole != RoleNone)
        return facts.forcedRole;

    static constexpr std::uint8_t kNaturalOrder[] = { RoleTank, RoleHealer, RoleDps };
    for (std::uint8_t role : kNaturalOrder)
        if ((facts.naturalRoles & role) != 0 && !HeldByHuman(facts.heldByHumans, role))
            return role;

    static constexpr std::uint8_t kFallbackOrder[] = { RoleDps, RoleHealer, RoleTank };
    for (std::uint8_t role : kFallbackOrder)
        if (ClassFillsRole(facts.classId, role) && !HeldByHuman(facts.heldByHumans, role))
            return role;

    for (std::uint8_t role : kNaturalOrder)
        if ((facts.naturalRoles & role) != 0)
            return role;
    return RoleDps;
}

// The roles still to be filled, tank first, then healer, then damage. `playerRole` is the queuing player's own slot;
// `filled` are the engine role bits of the bots already in the party for this player. A solo dps player gets
// {tank, healer, dps, dps}.
inline std::vector<std::uint8_t> MissingSlots(std::uint8_t playerRole, std::vector<std::uint8_t> const& filled)
{
    std::size_t tank = 1, healer = 1, dps = 3;   // LFG_TANKS_NEEDED, LFG_HEALERS_NEEDED, LFG_DPS_NEEDED
    auto const take = [](std::size_t& count, std::uint8_t role)
    {
        if (role != RoleNone && count)
            --count;
    };
    take(tank, playerRole == RoleTank ? RoleTank : RoleNone);
    take(healer, playerRole == RoleHealer ? RoleHealer : RoleNone);
    take(dps, playerRole == RoleDps ? RoleDps : RoleNone);
    for (std::uint8_t role : filled)
    {
        take(tank, role == RoleTank ? RoleTank : RoleNone);
        take(healer, role == RoleHealer ? RoleHealer : RoleNone);
        take(dps, role == RoleDps ? RoleDps : RoleNone);
    }
    std::vector<std::uint8_t> missing;
    missing.reserve(tank + healer + dps);
    for (std::size_t i = 0; i < tank; ++i)
        missing.push_back(RoleTank);
    for (std::size_t i = 0; i < healer; ++i)
        missing.push_back(RoleHealer);
    for (std::size_t i = 0; i < dps; ++i)
        missing.push_back(RoleDps);
    return missing;
}

// One bot as the fill reads it. `naturalRoles` is ai::BotRoles from AiFactory::GetPlayerRoles (ChatHelper.h:16-19, the
// bot's own spec); `classId` is the core class id. Nothing here is a core or engine type.
struct CandidateFacts
{
    bool inWorld = false;
    bool free = false;               // BotMgr::IsFreeBot: masterless and ungrouped
    bool grouped = false;
    bool hasMaster = false;
    bool hasBrain = false;           // the engine brain exists (BotMgr::FollowStatus)
    bool inBattleground = false;
    bool inBattlegroundQueue = false;
    bool teleporting = false;
    bool flying = false;
    bool inCombat = false;
    bool alive = false;
    bool claimed = false;            // another queued player's fill already took it
    bool owned = false;              // the player's own bot, not a free pool bot: allowed even though it has a master
    std::uint32_t level = 0;
    std::uint32_t team = 0;
    std::uint8_t naturalRoles = 0;
    unsigned classId = 0;
};

enum class Refusal : std::uint8_t
{
    None,
    NotInWorld,
    NotFree,
    Grouped,
    NoBrain,
    InBattleground,
    Teleporting,
    Flying,
    InCombat,
    Dead,
    LowLevel,
    OtherTeam,
    Claimed,
    WrongRole,      // the bot's spec does not cover the slot and borrowing is off
    NoKit,          // borrowing is on but the class has no kit for the slot
};

inline char const* RefusalName(Refusal refusal)
{
    switch (refusal)
    {
        case Refusal::None: return "none";
        case Refusal::NotInWorld: return "not-in-world";
        case Refusal::NotFree: return "not-free";
        case Refusal::Grouped: return "grouped";
        case Refusal::NoBrain: return "no-engine";
        case Refusal::InBattleground: return "in-battleground";
        case Refusal::Teleporting: return "teleporting";
        case Refusal::Flying: return "in-flight";
        case Refusal::InCombat: return "in-combat";
        case Refusal::Dead: return "dead";
        case Refusal::LowLevel: return "low-level";
        case Refusal::OtherTeam: return "other-team";
        case Refusal::Claimed: return "claimed";
        case Refusal::WrongRole: return "wrong-role";
        case Refusal::NoKit: return "no-kit";
    }
    return "unknown";
}

// Why this bot cannot fill `role` for a player of `playerTeam`; Refusal::None means it can. With borrowing off a bot
// fills only a role its own spec covers (TortoiseBots' RoleMismatchReason); with the key on, any class with a kit for
// the slot may borrow it (AiPlayerbot.RandomBotLftAllowRoleBorrow).
inline Refusal CandidateRefusal(CandidateFacts const& bot, std::uint8_t role, std::uint32_t playerTeam, bool allowBorrow)
{
    if (role != RoleTank && role != RoleHealer && role != RoleDps)
        return Refusal::WrongRole;
    if (!bot.inWorld)
        return Refusal::NotInWorld;
    // A player's own bot keeps its master; free pool bots must have none.
    if (!bot.owned && (!bot.free || bot.hasMaster))
        return Refusal::NotFree;
    if (bot.grouped)
        return Refusal::Grouped;
    if (bot.inBattleground || bot.inBattlegroundQueue)
        return Refusal::InBattleground;
    if (bot.teleporting)
        return Refusal::Teleporting;
    if (bot.flying)
        return Refusal::Flying;
    if (bot.inCombat)
        return Refusal::InCombat;
    if (!bot.alive)
        return Refusal::Dead;
    if (bot.level < 10)
        return Refusal::LowLevel;
    if (!bot.hasBrain)
        return Refusal::NoBrain;
    if (bot.team != playerTeam)
        return Refusal::OtherTeam;
    if (bot.claimed)
        return Refusal::Claimed;
    if ((bot.naturalRoles & role) == 0)
    {
        if (!allowBorrow)
            return Refusal::WrongRole;
        if (!ClassFillsRole(bot.classId, role))
            return Refusal::NoKit;
    }
    return Refusal::None;
}

inline bool CandidateEligible(CandidateFacts const& bot, std::uint8_t role, std::uint32_t playerTeam, bool allowBorrow)
{
    return CandidateRefusal(bot, role, playerTeam, allowBorrow) == Refusal::None;
}

struct Choice
{
    long index = -1;        // index into the facts vector, -1 = none
    bool borrowed = false;  // eligible only through borrowing
};

// The core's carry-XP block (Classic.DungeonCarryXpBlock, on by default): in a five-player party a member more than 12
// levels above the mobs gives the whole party no kill XP. 12 above is still inside the block; 13 is refused. `mobLevel`
// 0 means the mobs are unknown (the level band is unknown, or a raid), and then every level is fine.
inline bool CarryXpSpreadOk(std::uint32_t memberLevel, std::uint32_t mobLevel)
{
    return mobLevel == 0 || memberLevel <= mobLevel + 12;
}

// One advertised five-player dungeon: its lowest mob level (the level the crew is capped against) and its highest (the
// level of the last mob a player still earns XP from). 0 = unknown.
struct XpBand
{
    std::uint32_t floor = 0;
    std::uint32_t ceiling = 0;
};

// The mob level one band caps at: its floor, or 0 once the player is more than 12 levels above its highest mob, when
// the player gives the party no kill XP in that dungeon at all. An unknown ceiling cannot prove the dungeon outgrown,
// so the floor stays.
inline std::uint32_t BandCap(std::uint32_t playerLevel, XpBand band)
{
    if (!band.floor)
        return 0;
    if (band.ceiling && !CarryXpSpreadOk(playerLevel, band.ceiling))
        return 0;
    return band.floor;
}

// The mob level a fill caps its candidates against: the lowest floor among the dungeons the player still earns kill XP
// in. A dungeon the player is more than 12 levels above takes no part (`BandCap`), so a level-up drops only the dungeons
// outgrown, and a listing naming several dungeons never switches the cap off for the others. 0 = no cap.
inline std::uint32_t EffectiveXpFloor(std::uint32_t playerLevel, std::vector<XpBand> const& bands)
{
    std::uint32_t cap = 0;
    for (XpBand band : bands)
    {
        std::uint32_t const floor = BandCap(playerLevel, band);
        if (floor && (!cap || floor < cap))
            cap = floor;
    }
    return cap;
}

// One dungeon's band, for a caller that resolved a single map (the manual `.bot lfg join`).
inline std::uint32_t EffectiveXpFloor(std::uint32_t playerLevel, std::uint32_t floor, std::uint32_t ceiling)
{
    return BandCap(playerLevel, XpBand{ floor, ceiling });
}

// The level the cap is judged against: the lowest among the party's real players. The listing's own level seeds it and
// the other members can only lower it, so one friend below the mobs keeps the cap on for the whole party. A level 0
// (unknown) is no floor.
inline std::uint32_t LowestLevel(std::uint32_t listingLevel, std::vector<std::uint32_t> const& memberLevels)
{
    std::uint32_t lowest = listingLevel;
    for (std::uint32_t level : memberLevels)
        if (level && (!lowest || level < lowest))
            lowest = level;
    return lowest;
}

// The best candidate for one slot: a bot whose own spec covers the role first, then the smallest level gap to the
// player, then the lowest index (the caller passes the bots in guid order). A borrowed bot never beats a natural one.
// `xpMobLevel` is the mob level the crew is capped against (`EffectiveXpFloor`; 0 = no cap): a candidate the carry-XP
// block would refuse (`CarryXpSpreadOk`) is skipped. Every five-player fill today is an XP run; a raid passes 0.
inline Choice PickCandidate(std::vector<CandidateFacts> const& bots, std::uint8_t role, std::uint32_t playerLevel,
    std::uint32_t playerTeam, bool allowBorrow, std::uint32_t xpMobLevel = 0)
{
    Choice best;
    std::uint32_t const cap = xpMobLevel;
    std::uint32_t bestGap = 0;
    bool bestNatural = false;
    for (std::size_t i = 0; i < bots.size(); ++i)
    {
        if (!CandidateEligible(bots[i], role, playerTeam, allowBorrow) || !CarryXpSpreadOk(bots[i].level, cap))
            continue;
        bool const natural = (bots[i].naturalRoles & role) != 0;
        std::uint32_t const gap = bots[i].level > playerLevel ? bots[i].level - playerLevel : playerLevel - bots[i].level;
        bool const better = best.index < 0 ||
            (natural && !bestNatural) ||
            (natural == bestNatural && gap < bestGap);
        if (better)
        {
            best.index = long(i);
            best.borrowed = !natural;
            bestGap = gap;
            bestNatural = natural;
        }
    }
    return best;
}

// The live facts of the player whose party the fill has been topping up.
struct PlayerFacts
{
    bool online = false;
    bool inWorld = false;
    bool inGroup = false;
    bool hasClaims = false;   // a fill bot already joined: a solo player waiting for the first bot is not in a party yet
};

// The fill lets go of every bot it grouped once the player is gone or out of the party.
inline bool ShouldRelease(PlayerFacts const& player)
{
    return !player.online || !player.inWorld || (player.hasClaims && !player.inGroup);
}

// A party holds five (MAX_GROUP_SIZE): the player and four bots.
inline bool PartyComplete(std::size_t members)
{
    return members >= 5;
}

// A bot the fill added has to go when a re-post lowers the cap under it: it is fill-owned (a player's own bot stays),
// still outside an instance (a crew already inside finishes the run), and its level would deny the party the kill XP
// the new listing keeps. A cap of 0 (none left to keep) releases nobody.
inline bool ClaimAboveCap(std::uint32_t botLevel, bool owned, bool inInstance, std::uint32_t cap)
{
    return !owned && !inInstance && !CarryXpSpreadOk(botLevel, cap);
}

} // namespace lfgfill
} // namespace TortoiseBots
