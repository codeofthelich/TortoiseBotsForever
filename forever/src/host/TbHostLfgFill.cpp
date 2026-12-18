// the Group Finder fill and its list of waiting players, see host/TbHostLfgFill.h.
//
// A Group Finder listing and the manual `.bot lfg` shortcut share one fill: a listing arms its timer when it is posted
// and the same pass tops up every due entry, at most AiPlayerbot.RandomBotLftMaxFillsPerInterval bots per pass. A bot is
// picked by the pure policy, grouped with the player through BotMgr::GroupWith (the core's own invite/accept path), given
// the group's LFG role bit (Group::SetLfgRoles, the write LFGMgr::MakeNewGroup makes) and the kit role (h3::SetBotRole,
// the `.tb role` commit). Nothing here reads or writes sLFGMgr: the listing board is the core's, the fill and its timer
// are the module's.
#include "host/TbHostLfgFill.h"
#include "host/TbGroupFinderPure.h"
#include "host/TbH3.h"
#include "host/TbHostBotLfg.h"
#include "behavior/PlayerConvenience.h"
#include "host/TbHostGroupFinder.h"
#include "host/TbHostLfgRoles.h"
#include "host/TbLfgFillPure.h"
#include "host/TbOrdersApi.h"
#include "host/player/TbPlayerCmd.h"


#include "host/TbEngineBrain.h"
#include "TbBotMgr.h"

#include "Config.h"
#include "DB2Stores.h"
#include "Group.h"
#include "LFG.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "StringFormat.h"
#include "WorldSession.h"
#include "RBAC.h"
#include "playerbot/PlayerbotAIConfig.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace lfg
{
namespace
{
// One bot the fill put in a party, and the slot it fills.
struct Claim
{
    ObjectGuid bot;
    std::uint8_t role = 0;
    bool owned = false;   // the player's own bot: release keeps its master, it does not become a free pool bot
    std::string bringRefusal;   // last instance-bring refusal code logged for this claim (throttles the log line)
};

// The queue of one player. A player has one entry: joining again is refused (`already-queued`).
struct Entry
{
    ObjectGuid player;
    std::string playerName;
    std::uint32_t dungeon = 0;       // the LFG dungeon id, or the Group Finder activity id
    std::string dungeonName;
    std::vector<lfgfill::XpBand> xpBands;   // a listing's advertised five-player dungeons (#1079); empty = unknown
    std::uint8_t role = 0;
    std::uint8_t size = 5;
    bool listing = false;            // the entry came from a Group Finder listing
    bool complete = false;
    groupfinder::FillTimer timer;
    std::vector<Claim> claims;
    std::set<std::uint8_t> reported;   // roles whose "no candidate" or refusal was already logged, so the pass is not noisy
};

struct State
{
    bool configured = false;
    bool enabled = false;
    bool carryXpBlock = true;   // Classic.DungeonCarryXpBlock, read once per config load
    std::uint32_t intervalMs = 15000;
    std::uint32_t maxPerPass = 1;
    bool allowBorrow = false;
    std::uint32_t elapsedMs = 0;
    bool logged = false;
    bool loggedOn = false;
    std::map<std::uint64_t, Entry> entries;
};

State& S()
{
    static State state;
    return state;
}
} // namespace

// #1029 follow-up #5: the fill's own claims, read by the orders' spec guard (h3::RoleHeldByFeature in TbOrders.cpp).
bool FillHoldsBot(ObjectGuid const& guid)
{
    for (auto const& [key, entry] : S().entries)
        for (Claim const& claim : entry.claims)
            if (claim.bot == guid)
                return true;
    return false;
}

bool FillClaimsBotFor(ObjectGuid const& player, ObjectGuid const& bot)
{
    auto itr = S().entries.find(player.GetCounter());
    if (itr == S().entries.end())
        return false;
    for (Claim const& claim : itr->second.claims)
        if (claim.bot == bot)
            return true;
    return false;
}

// The core's own switch (#1079), read at config load (LoadConfig) rather than on every ask: the fill asks it for every
// slot and TryForm asks it per search, and a config without the key would warn on every ask (Config.cpp:345). The pinned
// core defaults it on; an older core without the key keeps the default.
bool CarryXpBlockOn()
{
    return S().carryXpBlock;
}

namespace
{
// The legacy `sLog` of botpch_forever.h replaces the core's, so TC_LOG_* does not compile after it; its proxy writes the
// same line to the server log (forever-compat-shim.h, CmangosLogProxy). The text is an argument, never a format.
void LogLine(std::string const& text)
{
    sLog.outString("%s", ("TortoiseBots: Group Finder fill: " + text).c_str());
}

std::string ClassName(Player* bot)
{
    if (ChrClassesEntry const* entry = sChrClassesStore.LookupEntry(bot->GetClass()))
        if (entry->Name[LOCALE_enUS])
            return entry->Name[LOCALE_enUS];
    return "class " + std::to_string(unsigned(bot->GetClass()));
}

std::string BotName(ObjectGuid guid)
{
    Player* bot = ObjectAccessor::FindPlayer(guid);
    return bot ? bot->GetName() : guid.ToString();
}

// The role of one member who is not the listing's player: a bot this fill claimed, a bot's group LFG bit then its
// natural spec, and for a human the same fallback the listing player uses (LFG/listing role, party role, remembered
// role, specialization). A missing role counts as damage, so a partial group never asks for a fifth member.
std::uint8_t MemberRole(Group* group, ObjectGuid guid, Entry const& entry)
{
    for (Claim const& claim : entry.claims)
        if (claim.bot == guid)
            return claim.role;
    if (BotMgr::Instance().IsBot(guid))
    {
        if (group)
            if (std::uint8_t const core = lfgfill::EngineRoleOfCore(group->GetLfgRoles(guid)))
                return core;
        if (Player* member = ObjectAccessor::FindPlayer(guid))
        {
            std::uint8_t const natural = h3::BotNaturalRoles(member);
            if (natural & lfgfill::RoleTank)
                return lfgfill::RoleTank;
            if (natural & lfgfill::RoleHealer)
                return lfgfill::RoleHealer;
            if (natural & lfgfill::RoleDps)
                return lfgfill::RoleDps;
            if (ChrSpecializationEntry const* spec = member->GetPrimarySpecializationEntry())
                return groupfinder::RoleOfSpecializationRole(spec->Role);
        }
        return lfgfill::RoleDps;
    }
    return lfgroles::RoleOfGuid(guid, group);
}

// The roles the other members already hold. A real player who joined while the listing's timer ran is counted here, so
// the fill never adds a bot the player's own group already has.
std::vector<std::uint8_t> FilledRoles(Entry const& entry, Player* player)
{
    std::vector<std::uint8_t> filled;
    if (!player)
    {
        filled.reserve(entry.claims.size());
        for (Claim const& claim : entry.claims)
            filled.push_back(claim.role);
        return filled;
    }
    Group* group = player->GetGroup();
    if (!group)
        return filled;
    filled.reserve(group->GetMembersCount());
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (slot.guid != entry.player)
            filled.push_back(MemberRole(group, slot.guid, entry));
    return filled;
}

std::vector<std::string> NeedNames(Entry const& entry, Player* player)
{
    std::vector<std::string> names;
    for (std::uint8_t role : lfgfill::MissingSlots(entry.role, FilledRoles(entry, player)))
        names.push_back(lfgfill::RoleName(role));
    return names;
}

// The specs are read once: EnsureConfig remembers its success, so a reload never changes them (TB reads them at
// Initialize for the same reason). The fallbacks are TB's defaults (PlayerbotAIConfig.cpp:999-1002).
void LoadConfig()
{
    // Read before the engine gate: the world's config load sets the cache, so a server whose conf lacks the key does not
    // read (and warn about) it on every fill slot. quiet, because the key is the core's and an older core lacks it.
    S().carryXpBlock = sConfigMgr->GetBoolDefault("Classic.DungeonCarryXpBlock", true, true);
    if (!engine::ConfigReady())
        return;
    State& s = S();
    s.configured = true;
    s.enabled = sPlayerbotAIConfig.enabled && sPlayerbotAIConfig.randomBotLftEnabled;
    s.intervalMs = std::clamp<std::uint32_t>(sPlayerbotAIConfig.randomBotLftUpdateInterval, 5000, 60000);
    s.maxPerPass = std::clamp<std::uint32_t>(sPlayerbotAIConfig.randomBotLftMaxFillsPerInterval, 0, 5);
    s.allowBorrow = sPlayerbotAIConfig.randomBotLftAllowRoleBorrow;
    if (!s.logged || s.loggedOn != s.enabled)
    {
        s.logged = true;
        s.loggedOn = s.enabled;
        if (s.enabled)
            LogLine(Trinity::StringFormat("enabled interval {} ms max {} per pass borrow {}", s.intervalMs, s.maxPerPass,
                s.allowBorrow ? 1 : 0));
        else
            LogLine("disabled (AiPlayerbot.RandomBotLftEnabled = 0)");
    }
}

// The engine config loads on its first brain; before that the keys are not readable (PlayerbotAIConfig::enabled has no default).
bool EnsureConfigured()
{
    State& s = S();
    if (s.configured)
        return true;
    if (!engine::Built() || !engine::ConfigReady())
        return false;
    LoadConfig();
    return s.configured;
}

bool ClaimedByAnother(ObjectGuid bot, Entry const& self)
{
    for (auto const& [key, entry] : S().entries)
    {
        if (&entry == &self)
            continue;
        for (Claim const& claim : entry.claims)
            if (claim.bot == bot)
                return true;
    }
    return false;
}

void LogComplete(Entry const& entry)
{
    std::string tank, healer, dps;
    auto const add = [&](std::string const& name, std::uint8_t role)
    {
        if (role == lfgfill::RoleTank)
            tank = name;
        else if (role == lfgfill::RoleHealer)
            healer = name;
        else if (role == lfgfill::RoleDps)
            dps += (dps.empty() ? "" : ",") + name;
    };
    add(entry.playerName, entry.role);
    for (Claim const& claim : entry.claims)
        add(BotName(claim.bot), claim.role);
    LogLine("party complete for " + entry.playerName + ": tank=" + (tank.empty() ? "-" : tank) + ", healer=" +
        (healer.empty() ? "-" : healer) + ", dps=" + (dps.empty() ? "-" : dps));
}

// Lets go of one bot this entry grouped: the kit role goes, the bot leaves the party, and (when nothing else holds it)
// it plays free again. A bot someone else took over meanwhile is left alone.
void ReleaseClaim(Player* player, Claim const& claim, char const* why)
{
    Group* playerGroup = player ? player->GetGroup() : nullptr;
    Player* bot = ObjectAccessor::FindPlayer(claim.bot);
    if (!bot || !bot->IsInWorld())
        return;
    // A bot that left for another party keeps it; only the role this fill forced is cleared.
    if (playerGroup && bot->GetGroup() && bot->GetGroup() != playerGroup)
    {
        std::string how;
        h3::RestoreBotRole(claim.bot, 0, how);
        return;
    }
    // BotMgr::Ungroup clears the master, so an owned bot's has to be put back.
    ObjectGuid const master = BotMgr::Instance().MasterOf(claim.bot);
    std::string code, detail;
    h3::SetBotRole(bot, 0, code, detail);
    BotMgr::Instance().Ungroup(claim.bot);
    if (claim.owned)
    {
        if (!master.IsEmpty())
            BotMgr::Instance().SetMaster(claim.bot, master);
        LogLine("released " + bot->GetName() + " back to its owner (" + why + ")");
        return;
    }
    if (!bot->GetGroup() && !BotMgr::Instance().MasterOf(claim.bot).IsEmpty())
        BotMgr::Instance().SetMaster(claim.bot, ObjectGuid::Empty);
    std::string const refusal = BotMgr::Instance().SetFree(claim.bot, true);
    if (refusal.empty())
        LogLine("released " + bot->GetName() + " (" + why + ")");
    else
        LogLine("left " + bot->GetName() + " where it is (" + refusal + ")");
}

// Lets go of every bot this entry grouped.
void ReleaseClaims(Entry& entry, char const* why)
{
    Player* player = ObjectAccessor::FindPlayer(entry.player);
    for (Claim const& claim : entry.claims)
        ReleaseClaim(player, claim, why);
    entry.claims.clear();
    entry.complete = false;
    entry.reported.clear();
}

// Whether a party member is already inside an instance (or on its way in, or dead): a re-post must not take a member out
// of a run that is under way, so the cap release waits until the party is back out. A far teleport leaves the old map
// before the destination map is entered, and FindPlayer misses that member, so the connected player is asked and a
// teleport counts. A wipe leaves every member a ghost on the continent while the corpses lie in the instance: the run is
// not over, so a dead member and a corpse in an instance count too. A connected member between maps has no map to read
// (GetMap() would assert): its location is not known yet, so that defers as well.
bool PartyInInstance(Group* group)
{
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindConnectedPlayer(slot.guid);
        if (!member)
            continue;
        if (member->IsBeingTeleported())
            return true;
        if (!member->IsAlive())
            return true;
        if (member->HasCorpse())
            if (MapEntry const* corpseMap = sMapStore.LookupEntry(member->GetCorpseLocation().GetMapId()))
                if (corpseMap->Instanceable())
                    return true;
        Map* const map = member->FindMap();
        if (!map)
            return true;
        if (map->Instanceable())
            return true;
    }
    return false;
}

// A re-post for a lower dungeon drops the cap under bots this fill already added: they go so the new listing keeps its
// kill XP, and the freed seats fill again on the listing's timer. A player's own bot and a bot already in the instance
// stay, and so does every claim while any party member is inside an instance (a bot zoning in or back from a death is
// not yet on the instance map); `cap` 0 (nothing left to keep) releases nobody. A claim whose bot no longer shares the
// player's party is stale (a solo re-post after the party broke up): it is dropped without touching the bot, which the
// party it stayed with still needs.
void ReleaseClaimsAboveCap(Entry& entry, Player* player, std::uint32_t cap)
{
    Group* playerGroup = player ? player->GetGroup() : nullptr;
    bool const defer = PartyInInstance(playerGroup);
    for (auto itr = entry.claims.begin(); itr != entry.claims.end();)
    {
        Player* bot = ObjectAccessor::FindConnectedPlayer(itr->bot);
        // A bot in a far teleport is off its old map for a moment: its claim stays, so a later pass judges it after it
        // lands instead of leaving it above the cap with nobody watching.
        bool const away = !bot || (!bot->IsBeingTeleported() && !bot->IsInWorld());
        if (!playerGroup || away || bot->GetGroup() != playerGroup)
        {
            itr = entry.claims.erase(itr);
            entry.complete = false;
            entry.reported.clear();
            continue;
        }
        if (defer || bot->IsBeingTeleported())
            break;
        Map* const botMap = bot->FindMap();
        bool const inInstance = botMap && botMap->Instanceable();
        if (lfgfill::ClaimAboveCap(bot->GetLevel(), itr->owned, inInstance, cap))
        {
            ReleaseClaim(player, *itr, "above the new listing's cap");
            itr = entry.claims.erase(itr);
            entry.complete = false;
            entry.reported.clear();
            continue;
        }
        ++itr;
    }
}

// A claim whose bot left the party (or the world) is dropped; the slot is filled again on the next pass. A bot in a far
// teleport is still in the party, so it keeps its claim until it lands.
void DropLostClaims(Entry& entry, Player* player)
{
    for (auto itr = entry.claims.begin(); itr != entry.claims.end();)
    {
        Player* bot = ObjectAccessor::FindConnectedPlayer(itr->bot);
        bool const away = !bot || (!bot->IsBeingTeleported() && !bot->IsInWorld());
        if (!player || away || bot->GetGroup() != player->GetGroup())
        {
            itr = entry.claims.erase(itr);
            entry.complete = false;
            entry.reported.clear();
            continue;
        }
        ++itr;
    }
}

// A claim bot still outside while its player is inside a dungeon copy is brought in beside the player, through the
// group-summon service (which claims an unowned copy for the party and refuses, with its reason logged once per
// code, a locked/full/other-party copy or a fight). The engine's own catch-up never crosses maps (PlayerbotAI.cpp:
// the dungeon entry and the run's summons own that), so the fill brings its own claims in.
void BringClaimsIntoPlayerInstance(Entry& entry, Player* player)
{
    if (!player || !player->IsAlive() || player->IsBeingTeleported() || player->IsInFlight())
        return;
    Map* const playerMap = player->FindMap();
    if (!playerMap || !playerMap->IsDungeon())
        return;
    Group* const group = player->GetGroup();
    if (!group)
        return;

    for (Claim& claim : entry.claims)
    {
        Player* const bot = ObjectAccessor::FindConnectedPlayer(claim.bot);
        if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->IsInFlight() || !bot->IsAlive() ||
            bot->GetGroup() != group)
            continue;
        if (bot->GetMapId() == player->GetMapId() && bot->GetInstanceId() == player->GetInstanceId())
            continue;

        TortoiseBots::SummonConditions conditions;
        conditions.cooldown = 20;
        TortoiseBots::PlayerConvenience::SummonOutcome const outcome =
            TortoiseBots::PlayerConvenience::Instance().RequestGroupSummon(player, bot, conditions,
                /*requireMaster*/ false, /*joinDestParty*/ true);
        if (outcome.started)
        {
            claim.bringRefusal.clear();
            LogLine(bot->GetName() + " brought into " + entry.playerName + "'s instance");
        }
        else if (outcome.code != claim.bringRefusal)
        {
            claim.bringRefusal = outcome.code;
            // The pass right after a started summon finds its cooldown: the bot is on its way, not refused.
            if (outcome.code != "on-cooldown")
                LogLine(bot->GetName() + " cannot enter " + entry.playerName + "'s instance yet: " +
                    (outcome.text.empty() ? outcome.code : outcome.text));
        }
    }
}

// The party's own level for the cap: the lowest among its online real players. A bot member never lowers it (the fill's
// own bots are the side the cap holds back), and an offline member is skipped: their level is not current.
std::uint32_t XpJudgeLevel(Player* player)
{
    if (!player)
        return 0;
    std::vector<std::uint32_t> memberLevels;
    if (Group* group = player->GetGroup())
    {
        memberLevels.reserve(group->GetMembersCount());
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (!BotMgr::Instance().IsBot(slot.guid))
                if (Player* member = ObjectAccessor::FindPlayer(slot.guid))
                    memberLevels.push_back(member->GetLevel());
    }
    return lfgfill::LowestLevel(player->GetLevel(), memberLevels);
}

// The mob level the fill caps its candidates against (#1079, Classic.DungeonCarryXpBlock). A listing carries every
// five-player dungeon it advertises, floor and highest mob (the hook resolves them), and the cap is the lowest floor
// among the dungeons the party still earns kill XP in (`EffectiveXpFloor`): a level-up or a listing naming several
// dungeons never drops a floor that still matters, and a dungeon the party is more than 12 levels above never switches
// the cap off for the others. A manual `.bot lfg join` stores the client's LFG dungeon id, whose map names the
// five-player rows: its lowest floor capped the same way against its highest mob. A raid, a map with no five-player row,
// or a server with the rule off reads 0: no cap. Only an entry that resolves to neither falls back to the party's level.
std::uint32_t XpMobLevel(Entry const& entry, Player* player)
{
    if (!CarryXpBlockOn())
        return 0;
    std::uint32_t const partyLevel = XpJudgeLevel(player);
    if (!partyLevel)
        return 0;
    if (entry.listing)
        return lfgfill::EffectiveXpFloor(partyLevel, entry.xpBands);
    if (LFGDungeonsEntry const* dungeon = sLFGDungeonsStore.LookupEntry(entry.dungeon))
        return lfgfill::EffectiveXpFloor(partyLevel, groupfinder::LowestDungeonFloor(std::uint32_t(dungeon->MapID)),
            groupfinder::HighestDungeonCeiling(std::uint32_t(dungeon->MapID)));
    return partyLevel;
}

void Fill(Entry& entry, Player* player, std::uint32_t& budget)
{
    Group* group = player->GetGroup();
    if (group && lfgfill::PartyComplete(group->GetMembersCount()))
    {
        if (!entry.complete)
        {
            entry.complete = true;
            LogComplete(entry);
        }
        return;
    }

    // Bots in guid order, so two bots at the same level gap always resolve the same way (PickCandidate's index tie-break).
    std::vector<ObjectGuid> guids = BotMgr::Instance().BotGuids();
    for (Player* own : BotMgr::Instance().BotsOfMaster(entry.player))
        if (own && !own->GetGroup())
            guids.push_back(own->GetGUID());
    std::sort(guids.begin(), guids.end(), [](ObjectGuid const& left, ObjectGuid const& right)
    {
        return left.GetCounter() < right.GetCounter();
    });
    guids.erase(std::unique(guids.begin(), guids.end()), guids.end());
    std::vector<ObjectGuid> pool;
    std::vector<lfgfill::CandidateFacts> facts;
    std::uint32_t const playerTeam = std::uint32_t(player->GetTeam());
    for (ObjectGuid const& guid : guids)
    {
        Player* bot = BotMgr::Instance().FindBot(guid);
        if (!bot)
            continue;
        bool const owned = BotMgr::Instance().MasterOf(guid) == entry.player;
        pool.push_back(guid);
        facts.push_back(BotFacts(bot, ClaimedByAnother(guid, entry), owned));
    }

    while (budget)
    {
        std::vector<std::uint8_t> const missing = lfgfill::MissingSlots(entry.role, FilledRoles(entry, player));
        if (missing.empty())
            break;
        std::uint8_t const need = missing.front();
        // #1079: a bot more than 12 levels above the dungeon's lowest mobs would deny the party its kill XP
        // (Classic.DungeonCarryXpBlock); the cap is dropped only when the player is past the dungeon's highest mobs.
        lfgfill::Choice const choice =
            lfgfill::PickCandidate(facts, need, player->GetLevel(), playerTeam, S().allowBorrow, XpMobLevel(entry, player));
        if (choice.index < 0)
        {
            if (entry.reported.insert(need).second)
                LogLine("no free " + std::string(lfgfill::RoleName(need)) + " candidate for " + entry.playerName + " (" +
                    std::to_string(pool.size()) + " free bot(s) in the world)");
            break;
        }
        std::size_t const index = std::size_t(choice.index);
        ObjectGuid const botGuid = pool[index];
        Player* bot = ObjectAccessor::FindPlayer(botGuid);
        std::string const error = bot ? BotMgr::Instance().GroupWith(botGuid, entry.player) : "not in the world";
        if (!error.empty())
        {
            if (entry.reported.insert(need).second)
                LogLine(BotName(botGuid) + " cannot join as " + std::string(lfgfill::RoleName(need)) + ": " + error);
            pool.erase(pool.begin() + std::ptrdiff_t(index));
            facts.erase(facts.begin() + std::ptrdiff_t(index));
            continue;
        }
        std::string code, detail;
        if (!h3::SetBotRole(bot, need, code, detail))
        {
            if (entry.reported.insert(need).second)
                LogLine(BotName(botGuid) + " cannot play " + std::string(lfgfill::RoleName(need)) + ": " + code + " (" + detail + ")");
            BotMgr::Instance().Ungroup(botGuid);
            if (facts[index].owned)
                BotMgr::Instance().SetMaster(botGuid, entry.player);
            else
                BotMgr::Instance().SetFree(botGuid, true);
            pool.erase(pool.begin() + std::ptrdiff_t(index));
            facts.erase(facts.begin() + std::ptrdiff_t(index));
            continue;
        }
        group = player->GetGroup();
        if (group)
        {
            group->SetLfgRoles(botGuid, lfgfill::CoreRoleBits(need));
            group->SetLfgRoles(entry.player, lfgfill::CoreRoleBits(entry.role) | lfgfill::CoreRoleLeader);
        }
        entry.claims.push_back(Claim{ botGuid, need, facts[index].owned });
        entry.complete = false;
        entry.reported.clear();
        --budget;
        std::uint32_t const members = group ? group->GetMembersCount() : 2;
        LogLine(bot->GetName() + " joins as " + std::string(lfgfill::RoleName(need)) + " (" + ClassName(bot) + " " +
            std::to_string(bot->GetLevel()) + "), party " + std::to_string(members) + "/5");
        if (group && lfgfill::PartyComplete(members))
        {
            entry.complete = true;
            LogComplete(entry);
            break;
        }
    }
}

void Update(std::uint32_t diff)
{
    if (!EnsureConfigured())
        return;
    State& s = S();
    if (!s.enabled)
    {
        s.elapsedMs = 0;
        return;
    }
    for (auto& [key, entry] : s.entries)
        groupfinder::AdvanceTimer(entry.timer, diff);
    s.elapsedMs += diff;
    if (s.elapsedMs < s.intervalMs)
        return;
    s.elapsedMs = 0;

    std::uint32_t budget = s.maxPerPass;
    for (auto itr = s.entries.begin(); itr != s.entries.end();)
    {
        Entry& entry = itr->second;
        Player* player = ObjectAccessor::FindConnectedPlayer(entry.player);
        // A leader in a far teleport is off the world map for a moment; a pass in that window would read it as gone and
        // release the crew as the party walks into its dungeon. The entry and its claims wait for the leader to land.
        if (player && player->IsBeingTeleported())
        {
            ++itr;
            continue;
        }
        lfgfill::PlayerFacts facts;
        facts.online = player != nullptr;
        facts.inWorld = player && player->IsInWorld();
        facts.inGroup = player && player->GetGroup() != nullptr;
        facts.hasClaims = !entry.claims.empty();
        if (lfgfill::ShouldRelease(facts))
        {
            ReleaseClaims(entry, "player left");
            itr = s.entries.erase(itr);
            continue;
        }
        DropLostClaims(entry, player);
        // The listing belongs to the player's group as it was when posted. If the player joined another group and does
        // not lead it, stop filling; the entry stays to release the bots it already grouped when the player leaves.
        if (entry.listing && player->GetGroup() && !player->GetGroup()->IsLeader(entry.player))
        {
            entry.listing = false;
            groupfinder::CancelTimer(entry.timer);
            LogLine(entry.playerName + " no longer leads the group its listing named; the fill stopped");
            ++itr;
            continue;
        }
        // A five-player listing does not survive the party becoming a raid (StartListingFill refuses one): the fill and
        // its cap release stop, and the bots already grouped stay, as on a delist.
        if (entry.listing && player->GetGroup() && player->GetGroup()->isRaidGroup())
        {
            entry.listing = false;
            groupfinder::CancelTimer(entry.timer);
            LogLine(entry.playerName + "'s party became a raid; the five-player fill stopped");
            ++itr;
            continue;
        }
        // A re-post made inside an instance defers its cap release until the party is back out: retry it before the
        // fill, so a full party outside the instance is not left with bots above the listing's cap.
        if (entry.listing)
            ReleaseClaimsAboveCap(entry, player, XpMobLevel(entry, player));
        // A posted listing waits its timer out, so a real player who applies meanwhile takes the seat first.
        if (budget && groupfinder::TimerDue(entry.timer))
            Fill(entry, player, budget);
        BringClaimsIntoPlayerInstance(entry, player);
        ++itr;
    }
}

bool ParseDungeonId(std::string const& text, std::uint32_t& out)
{
    if (text.empty())
        return false;
    char* end = nullptr;
    unsigned long const id = std::strtoul(text.c_str(), &end, 10);
    if (!end || *end != '\0' || id == 0 || id > 0xFFFFFFul)
        return false;
    out = std::uint32_t(id);
    return true;
}

class LfgFillWorldScript : public WorldScript
{
public:
    LfgFillWorldScript() : WorldScript("tortoisebots_lfg_fill") { }

    void OnConfigLoad(bool /*reload*/) override
    {
        LoadConfig();
    }

    void OnWorldInitialized() override
    {
        if (!engine::Built() || !BotMgr::Instance().Enabled())
            return;
        if (!engine::ConfigReady())
            sLog.outError("%s", "TortoiseBots: Group Finder fill: the engine configuration is not loaded; the fill is off until it is");
        else
            LoadConfig();
    }

    void OnUpdate(std::uint32_t diff) override
    {
        Update(diff);
    }

    void OnShutdown() override
    {
        S().entries.clear();
    }
};
} // namespace

lfgfill::CandidateFacts BotFacts(Player* bot, bool claimed, bool owned)
{
    lfgfill::CandidateFacts facts;
    ObjectGuid const guid = bot->GetGUID();
    facts.inWorld = bot->IsInWorld();
    facts.free = BotMgr::Instance().IsFreePoolBot(guid);
    facts.owned = owned;
    facts.grouped = bot->GetGroup() != nullptr;
    facts.hasMaster = !BotMgr::Instance().MasterOf(guid).IsEmpty();
    bool away = false, blocked = false, hasBrain = false;
    std::uint32_t awaySeconds = 0;
    std::string blockedWhy;
    BotMgr::Instance().FollowStatus(guid, away, awaySeconds, blocked, blockedWhy, hasBrain);
    facts.hasBrain = hasBrain;
    facts.inBattleground = bot->InBattleground();
    facts.inBattlegroundQueue = bot->InBattlegroundQueue();
    facts.teleporting = bot->IsBeingTeleported();
    facts.flying = bot->IsInFlight();
    facts.inCombat = bot->IsInCombat();
    facts.alive = bot->IsAlive();
    facts.level = bot->GetLevel();
    facts.team = std::uint32_t(bot->GetTeam());
    facts.naturalRoles = h3::BotNaturalRoles(bot);
    facts.classId = unsigned(bot->GetClass());
    facts.claimed = claimed;
    return facts;
}

ListingFill StartListingFill(Player* player, std::uint32_t activity, std::string const& dungeonName, std::uint8_t role,
    std::uint8_t size, std::vector<lfgfill::XpBand> const& xpBands)
{
    ListingFill result;
    if (!EnsureConfigured())
    {
        result.code = "not-ready";
        result.detail = "the engine configuration is not loaded yet; the fill cannot start";
        return result;
    }
    if (!S().enabled)
    {
        result.code = "disabled";
        result.detail = "the fill is off (AiPlayerbot.RandomBotLftEnabled = 0)";
        return result;
    }
    if (!player || !player->IsInWorld() || !player->GetSession())
    {
        result.code = "not-in-world";
        result.detail = "the player must be in the world";
        return result;
    }
    if (role != lfgfill::RoleTank && role != lfgfill::RoleHealer && role != lfgfill::RoleDps)
    {
        result.code = "bad-role";
        result.detail = "the player's role is not known";
        return result;
    }
    if (size != 5)
    {
        result.code = "not-a-party";
        result.detail = "only a five-player dungeon is filled";
        return result;
    }
    Group* group = player->GetGroup();
    if (group)
    {
        if (group->isRaidGroup())
        {
            result.code = "raid";
            result.detail = "raids are not filled: a party holds five";
            return result;
        }
        if (!group->IsLeader(player->GetGUID()))
        {
            result.code = "not-leader";
            result.detail = "the player must lead the party the bots join";
            return result;
        }
    }

    result.dungeonName = dungeonName;
    auto itr = S().entries.find(player->GetGUID().GetCounter());
    if (itr != S().entries.end())
    {
        Entry& entry = itr->second;
        bool const listed = entry.listing;
        // A re-post carries the new listing: the pending fill keeps its timer but follows the newest dungeon and its
        // bands, so a switch to a lower-level dungeon cannot leave the old floors in place (#1079).
        entry.dungeon = activity;
        entry.dungeonName = dungeonName;
        entry.xpBands = xpBands;
        entry.role = role;
        entry.size = 5;
        if (listed)
        {
            // A lower dungeon can drop the cap under a bot this fill already added: it is released so the listing keeps
            // the kill XP it advertises, and the seat fills again on the timer.
            ReleaseClaimsAboveCap(entry, player, XpMobLevel(entry, player));
            result.code = "already-listed";
            result.detail = "that listing already has a fill timer";
            return result;
        }
        // A manual `.bot lfg` entry becomes the listing's fill: the bots already grouped stay unless the new cap is below
        // them.
        entry.listing = true;
        ReleaseClaimsAboveCap(entry, player, XpMobLevel(entry, player));
        entry.complete = false;
        entry.reported.clear();
        groupfinder::ArmTimer(entry.timer, S().intervalMs);
        result.need = NeedNames(entry, player);
        result.ok = true;
        std::string need;
        for (std::string const& name : result.need)
            need += (need.empty() ? "" : ", ") + name;
        LogLine(player->GetName() + " listed activity " + std::to_string(activity) + " (" + dungeonName + "); fill in " +
            std::to_string(S().intervalMs) + " ms; need " + need);
        return result;
    }
    if (group && group->GetMembersCount() >= MAX_GROUP_SIZE)
    {
        result.code = "party-full";
        result.detail = "the party already holds five";
        return result;
    }

    Entry entry;
    entry.player = player->GetGUID();
    entry.playerName = player->GetName();
    entry.dungeon = activity;
    entry.dungeonName = dungeonName;
    entry.xpBands = xpBands;
    entry.role = role;
    entry.size = 5;
    entry.listing = true;
    groupfinder::ArmTimer(entry.timer, S().intervalMs);
    result.need = NeedNames(entry, player);
    S().entries.emplace(entry.player.GetCounter(), entry);

    std::string need;
    for (std::string const& name : result.need)
        need += (need.empty() ? "" : ", ") + name;
    LogLine(entry.playerName + " listed activity " + std::to_string(activity) + " (" + dungeonName + "); fill in " +
        std::to_string(S().intervalMs) + " ms; need " + need);
    result.ok = true;
    return result;
}

void CancelListingFill(Player* player)
{
    if (!player)
        return;
    auto itr = S().entries.find(player->GetGUID().GetCounter());
    if (itr == S().entries.end() || !itr->second.listing)
        return;
    itr->second.listing = false;
    groupfinder::CancelTimer(itr->second.timer);
    if (itr->second.claims.empty())
    {
        S().entries.erase(itr);
        return;
    }
    LogLine(player->GetName() + " delisted; the bots already grouped stay until the player leaves");
}

bool IsQueued(Player* player)
{
    return player && S().entries.count(player->GetGUID().GetCounter()) != 0;
}

JoinResult Join(Player* player, std::uint32_t dungeonId, std::uint8_t role)
{
    JoinResult result;
    if (!EnsureConfigured())
    {
        result.code = "not-ready";
        result.detail = "the engine configuration is not loaded yet; the fill cannot start";
        return result;
    }
    if (!S().enabled)
    {
        result.code = "disabled";
        result.detail = "the fill is off (AiPlayerbot.RandomBotLftEnabled = 0)";
        return result;
    }
    if (!player || !player->IsInWorld() || !player->GetSession())
    {
        result.code = "not-in-world";
        result.detail = "the player must be in the world";
        return result;
    }
    if (role != lfgfill::RoleTank && role != lfgfill::RoleHealer && role != lfgfill::RoleDps)
    {
        result.code = "bad-role";
        result.detail = "the role is tank, healer (heal) or dps (damage)";
        return result;
    }
    LFGDungeonsEntry const* dungeon = sLFGDungeonsStore.LookupEntry(dungeonId);
    if (!dungeon)
    {
        result.code = "no-such-dungeon";
        result.detail = "no dungeon with that id in the client's dungeon list";
        return result;
    }
    if (IsQueued(player))
    {
        result.code = "already-queued";
        result.detail = "that player is already waiting (leave first)";
        return result;
    }
    if (Group* group = player->GetGroup())
    {
        if (group->isRaidGroup())
        {
            result.code = "raid";
            result.detail = "raids are not filled: a party holds five";
            return result;
        }
        if (!group->IsLeader(player->GetGUID()))
        {
            result.code = "not-leader";
            result.detail = "the player must lead the party the bots join";
            return result;
        }
        if (group->GetMembersCount() >= MAX_GROUP_SIZE)
        {
            result.code = "party-full";
            result.detail = "the party already holds five";
            return result;
        }
    }

    Entry entry;
    entry.player = player->GetGUID();
    entry.playerName = player->GetName();
    entry.dungeon = dungeonId;
    entry.dungeonName = dungeon->Name[LOCALE_enUS] ? dungeon->Name[LOCALE_enUS] : std::to_string(dungeonId);
    entry.role = role;
    entry.size = 5;
    groupfinder::ArmTimer(entry.timer, S().intervalMs);
    result.dungeonName = entry.dungeonName;
    result.need = NeedNames(entry, player);
    S().entries.emplace(entry.player.GetCounter(), entry);

    std::string need;
    for (std::string const& name : result.need)
        need += (need.empty() ? "" : ", ") + name;
    LogLine(entry.playerName + " queued " + lfgfill::RoleName(role) + " for dungeon " + std::to_string(dungeonId) + " (" +
        entry.dungeonName + "); need " + need);
    result.ok = true;
    return result;
}

LeaveResult Leave(Player* player)
{
    LeaveResult result;
    if (!player)
        return result;
    auto itr = S().entries.find(player->GetGUID().GetCounter());
    if (itr == S().entries.end())
        return result;
    result.queued = true;
    for (Claim const& claim : itr->second.claims)
        result.released.push_back(BotName(claim.bot));
    ReleaseClaims(itr->second, "player left");
    S().entries.erase(itr);
    return result;
}

std::vector<StatusRow> Rows()
{
    std::vector<StatusRow> rows;
    for (auto const& [key, entry] : S().entries)
    {
        StatusRow row;
        row.player = entry.playerName;
        row.dungeon = entry.dungeon;
        row.dungeonName = entry.dungeonName;
        row.role = entry.role;
        row.complete = entry.complete;
        row.need = NeedNames(entry, ObjectAccessor::FindPlayer(entry.player));
        for (Claim const& claim : entry.claims)
            row.filled.push_back(std::string(lfgfill::RoleName(claim.role)) + ":" + BotName(claim.bot));
        rows.push_back(row);
    }
    std::sort(rows.begin(), rows.end(), [](StatusRow const& left, StatusRow const& right)
    {
        return left.player < right.player;
    });
    return rows;
}

bool HandleLfg(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    h3::Words const args = h3::Split(tail);
    if (!h3::RequireBuilt(handler, args, "lfg"))
        return false;
    if (args.w.empty())
        return h3::Fail(handler, args, "lfg", "usage", ".tb lfg join <dungeon id> <tank|healer|dps> | .tb lfg status [<player>] | .tb lfg leave");

    std::string const verb = h3::Lower(args.w[0]);
    if (verb == "join")
    {
        Player* sender = h3::SenderPlayer(handler);
        if (!sender)
            return h3::Fail(handler, args, "lfg", "needs-player", "join in game: the group leader must be your own character");
        if (args.w.size() < 3)
            return h3::Fail(handler, args, "lfg", "usage", ".tb lfg join <dungeon id> <tank|healer|dps>");
        std::uint32_t dungeonId = 0;
        if (!ParseDungeonId(args.w[1], dungeonId))
            return h3::Fail(handler, args, "lfg", "bad-dungeon", args.w[1] + " is not a dungeon id (for example 39)");
        std::uint8_t const role = lfgfill::RoleOf(h3::Lower(args.w[2]));
        if (!role)
            return h3::Fail(handler, args, "lfg", "bad-role", "the role is tank, healer (heal) or dps (damage)");
        JoinResult const joined = Join(sender, dungeonId, role);
        if (!joined.ok)
            return h3::Fail(handler, args, "lfg", joined.code, joined.detail);
        h3::Reply reply(handler, args, "lfg");
        reply.Begin();
        h3::Rec rec("lfg");
        rec.S("player", sender->GetName()).N("dungeon", dungeonId).S("dungeon_name", joined.dungeonName)
            .S("role", lfgfill::RoleName(role)).S("state", "waiting").L("need", joined.need);
        reply.Line(rec);
        h3::Rec end("lfg");
        end.S("state", "queued").N("entries", 1);
        reply.End(end);
        return true;
    }
    if (verb == "status")
    {
        WorldSession* session = handler->GetSession();
        bool const gm = !session || session->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
        Player* sender = h3::SenderPlayer(handler);
        std::string const target = args.w.size() >= 2 ? args.w[1] : std::string();
        h3::Reply reply(handler, args, "lfg");
        reply.Begin();
        std::uint32_t shown = 0;
        for (StatusRow const& row : Rows())
        {
            if (!gm && (!sender || h3::Lower(row.player) != h3::Lower(sender->GetName())))
                continue;
            if (!target.empty() && h3::Lower(row.player) != h3::Lower(target))
                continue;
            h3::Rec rec("lfg");
            rec.S("player", row.player).N("dungeon", row.dungeon).S("dungeon_name", row.dungeonName)
                .S("role", lfgfill::RoleName(row.role)).S("state", row.complete ? "complete" : "waiting")
                .L("need", row.need);
            std::vector<std::vector<std::string>> filled;
            for (std::string const& pair : row.filled)
            {
                std::size_t const colon = pair.find(':');
                filled.push_back({ pair.substr(0, colon), pair.substr(colon + 1) });
            }
            rec.LP("filled", filled);
            reply.Line(rec);
            ++shown;
        }
        h3::Rec end("lfg");
        end.S("state", "ok").N("entries", shown);
        reply.End(end);
        return true;
    }
    if (verb == "leave")
    {
        Player* sender = h3::SenderPlayer(handler);
        if (!sender)
            return h3::Fail(handler, args, "lfg", "needs-player", "leave in game: the queue entry belongs to your own character");
        LeaveResult const left = Leave(sender);
        if (!left.queued)
            return h3::Fail(handler, args, "lfg", "not-queued", "that player is not waiting");
        h3::Reply reply(handler, args, "lfg");
        reply.Begin();
        h3::Rec rec("lfg");
        rec.S("player", sender->GetName()).S("state", "left").L("released", left.released);
        reply.Line(rec);
        h3::Rec end("lfg");
        end.S("state", "ok").N("released", left.released.size());
        reply.End(end);
        return true;
    }
    return h3::Fail(handler, args, "lfg", "unknown-verb", "join, status or leave");
}

bool HandlePlayerLfg(Player* who, std::string_view tail)
{
    if (!who)
        return false;
    auto const say = [who](std::string const& line) { TortoiseBots::player::Say(who, line); };
    auto const refuse = [who](char const* code, std::string const& detail) { TortoiseBots::player::Refuse(who, "lfg", code, detail); };
    auto const firstWord = [](std::string_view text, std::string_view& rest) -> std::string_view
    {
        std::size_t i = 0;
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        std::size_t const begin = i;
        while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        std::string_view const word = text.substr(begin, i - begin);
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        rest = text.substr(i);
        return word;
    };
    auto const needText = [](std::vector<std::string> const& names)
    {
        std::string out;
        for (std::string const& name : names)
            out += (out.empty() ? "" : ", ") + name;
        return out.empty() ? std::string("none") : out;
    };

    std::string_view rest;
    std::string const verb = h3::Lower(firstWord(tail, rest));
    if (verb.empty() || verb == "status")
    {
        bool found = false;
        StatusRow row;
        for (StatusRow const& candidate : Rows())
        {
            if (h3::Lower(candidate.player) != h3::Lower(who->GetName()))
                continue;
            row = candidate;
            found = true;
            break;
        }
        if (!found)
        {
            say("TortoiseBots: lfg: not queued (join <dungeon id> <tank|healer|dps>, or whisper inv to a bot crew in LookingForGroup)");
            return true;
        }
        std::string filled;
        for (std::string const& pair : row.filled)
            filled += (filled.empty() ? "" : ", ") + pair;
        say("TortoiseBots: lfg: " + std::string(row.complete ? "complete" : "waiting") + " for " + row.dungeonName + " (" +
            std::to_string(row.dungeon) + ") as " + lfgfill::RoleName(row.role) + "; need " + needText(row.need) +
            "; filled " + (filled.empty() ? std::string("none") : filled));
        return true;
    }
    if (verb == "join")
    {
        std::string_view const dungeonText = firstWord(rest, rest);
        std::string_view const roleText = firstWord(rest, rest);
        if (dungeonText.empty() || roleText.empty())
        {
            refuse("usage", ".bot lfg join <dungeon id> <tank|healer|dps>");
            return true;
        }
        std::uint32_t dungeonId = 0;
        if (!ParseDungeonId(std::string(dungeonText), dungeonId))
        {
            refuse("bad-dungeon", std::string(dungeonText) + " is not a dungeon id (for example 39)");
            return true;
        }
        std::uint8_t const role = lfgfill::RoleOf(h3::Lower(roleText));
        if (!role)
        {
            refuse("bad-role", "the role is tank, healer (heal) or dps (damage)");
            return true;
        }
        JoinResult const joined = Join(who, dungeonId, role);
        if (!joined.ok)
        {
            refuse(joined.code.c_str(), joined.detail);
            return true;
        }
        say("TortoiseBots: lfg: queued " + std::string(lfgfill::RoleName(role)) + " for " + joined.dungeonName + " (" +
            std::to_string(dungeonId) + "); need " + needText(joined.need));
        return true;
    }
    if (verb == "leave")
    {
        LeaveResult const left = Leave(who);
        if (!left.queued)
        {
            say("TortoiseBots: lfg: not queued");
            return true;
        }
        say("TortoiseBots: lfg: left; released " + std::to_string(left.released.size()) + " bot(s)");
        return true;
    }
    refuse("unknown-verb", "no such command; try .bot lfg join|status|leave");
    return true;
}

void RegisterScripts()
{
    new LfgFillWorldScript();
    groupfinder::RegisterScripts();
    botlfg::RegisterScripts();
}
} // namespace lfg
} // namespace TortoiseBots
