// The Classic Group Finder hooks, see host/TbHostGroupFinder.h.
//
// A player's listing starts host/TbHostLfgFill.cpp's fill timer, so the missing tank, healer or damage places are filled by
// bots only after real players have had their chance to apply. A search tops up the searcher's faction with bot-led
// groups: four free pool bots in the activity's level band, listed through GroupFinderListings::PostBotListing (a silent
// listing the core shows and accepts). A player who applies to or invites a bot of such a group is put into it, becomes
// its leader and the bots follow him; the listing is removed then. The pass is cheap: one 5 s tick over the few tracked
// listings, no world scan and no per-bot work.
#include "host/TbHostGroupFinder.h"
#include "host/TbGroupFinderPure.h"
#include "host/TbHostLfgFill.h"

#include "host/TbEngineBrain.h"
#include "host/TbOrdersApi.h"
#include "TbBotMgr.h"

#include "DB2Stores.h"
#include "Group.h"
#include "GroupFinderListings.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "SharedDefines.h"
#include "StringFormat.h"
#include "WorldSession.h"
#include "playerbot/PlayerbotAIConfig.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace groupfinder
{
namespace
{
struct Listing
{
    ObjectGuid leader;
    ObjectGuid group;
    ObjectGuid player;             // set once a player joined; the crew is then his party
    std::uint32_t activityId = 0;
    std::uint8_t minLevel = 0;
    std::uint8_t maxLevel = 0;
    std::uint8_t size = 5;
    std::uint8_t team = 0;
    bool live = true;
    std::vector<ObjectGuid> members;   // the four bots, the leader first
};

struct State
{
    bool configured = false;
    bool enabled = false;
    std::uint32_t maxListings = 2;
    std::uint32_t elapsedMs = 0;
    bool logged = false;
    bool loggedOn = false;
    std::map<std::uint64_t, Listing> listings;
};

State& S()
{
    static State state;
    return state;
}

void LogLine(std::string const& text)
{
    sLog.outString("%s", ("TortoiseBots: Group Finder: " + text).c_str());
}

std::uint8_t TeamOf(Player* player)
{
    return player->GetTeam() == ALLIANCE ? 1 : 2;
}

bool IsRealPlayer(Player* player)
{
    return player && player->GetSession() && !player->GetSession()->IsBot();
}

std::uint8_t RoleOfPlayer(Player* player)
{
    if (Group* group = player->GetGroup())
        if (std::uint8_t const role = lfgfill::EngineRoleOfCore(group->GetLfgRoles(player->GetGUID())))
            return role;
    if (ChrSpecializationEntry const* spec = player->GetPrimarySpecializationEntry())
        return RoleOfSpecializationRole(spec->Role);
    return lfgfill::RoleDps;
}

void LoadConfig()
{
    if (!engine::ConfigReady())
        return;
    State& s = S();
    s.configured = true;
    s.enabled = sPlayerbotAIConfig.enabled && sPlayerbotAIConfig.randomBotLftEnabled;
    s.maxListings = std::clamp<std::uint32_t>(sPlayerbotAIConfig.groupFinderMaxBotListings, 0, 10);
    if (!s.logged || s.loggedOn != s.enabled)
    {
        s.logged = true;
        s.loggedOn = s.enabled;
        if (s.enabled)
            LogLine(Trinity::StringFormat("enabled: at most {} bot-led listing(s) per faction", s.maxListings));
        else
            LogLine("disabled (AiPlayerbot.RandomBotLftEnabled = 0)");
    }
}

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

// Puts every bot of a bot-led group under the player who joined it: they follow him and answer his orders.
void HandOver(Listing& listing, ObjectGuid player)
{
    for (ObjectGuid const& member : listing.members)
        BotMgr::Instance().SetMaster(member, player);
}

std::string BotName(ObjectGuid guid)
{
    Player* bot = ObjectAccessor::FindPlayer(guid);
    return bot ? bot->GetName() : guid.ToString();
}

// Returns one bot of an ended listing to the free pool. A bot that left for another party keeps it: only the role this
// listing forced is cleared then.
void ReleaseMember(Listing& listing, ObjectGuid member)
{
    Player* bot = ObjectAccessor::FindPlayer(member);
    bool const inListingGroup = bot && bot->IsInWorld() && bot->GetGroup() &&
        bot->GetGroup()->GetGUID() == listing.group;
    if (!inListingGroup)
    {
        std::string how;
        h3::RestoreBotRole(member, 0, how);
        if (bot && bot->IsInWorld() && !bot->GetGroup() &&
            BotMgr::Instance().MasterOf(member) == listing.leader)
        {
            BotMgr::Instance().SetMaster(member, ObjectGuid::Empty);
            BotMgr::Instance().SetFree(member, true);
        }
        return;
    }
    std::string code, detail;
    h3::SetBotRole(bot, 0, code, detail);
    BotMgr::Instance().Ungroup(member);
    if (!bot->GetGroup() && BotMgr::Instance().MasterOf(member) == listing.leader)
        BotMgr::Instance().SetMaster(member, ObjectGuid::Empty);
    std::string const refusal = BotMgr::Instance().SetFree(member, true);
    if (!refusal.empty())
        LogLine("left " + bot->GetName() + " where it is (" + refusal + ")");
}

// Followers first: removing the leader first would make the core promote one of them and the release would work on the
// wrong group.
void ReleaseBots(Listing& listing)
{
    for (bool leaderPass : { false, true })
        for (ObjectGuid const& member : listing.members)
            if ((member == listing.leader) == leaderPass)
                ReleaseMember(listing, member);
    listing.members.clear();
}

void EndListing(Listing& listing, char const* why, bool releaseBots)
{
    Player* leader = ObjectAccessor::FindPlayer(listing.leader);
    std::string const name = leader ? leader->GetName() : listing.leader.ToString();
    if (leader)
        GroupFinderListings::RemoveBotListing(leader);
    if (releaseBots)
        ReleaseBots(listing);
    listing.live = false;
    LogLine("listing of " + name + " removed: " + why);
}

std::uint32_t CountForTeam(std::uint8_t team)
{
    std::uint32_t count = 0;
    for (auto const& [key, listing] : S().listings)
        if (listing.live && listing.team == team)
            ++count;
    return count;
}

bool HasListingFor(Player* player)
{
    std::uint8_t const team = TeamOf(player);
    for (auto const& [key, listing] : S().listings)
        if (listing.live && listing.team == team && player->GetLevel() >= listing.minLevel &&
            player->GetLevel() <= listing.maxLevel)
            return true;
    return false;
}

// Removes listings whose leader, group or members are gone, or which entered an instance without the hook seeing the
// player; a group a player took over is watched until he leaves it.
void Prune()
{
    State& s = S();
    for (auto itr = s.listings.begin(); itr != s.listings.end();)
    {
        Listing& listing = itr->second;
        if (!listing.player.IsEmpty())
        {
            // The player took the group over. Keep the bots with him while he is in it; when he leaves, hands them back.
            Player* player = ObjectAccessor::FindPlayer(listing.player);
            Player* leader = ObjectAccessor::FindPlayer(listing.leader);
            Group* group = leader ? leader->GetGroup() : nullptr;
            if (player && player->IsInWorld() && group && group->GetGUID() == listing.group &&
                group->IsMember(listing.player))
            {
                for (ObjectGuid const& gone : DepartedMembers(listing.members, [group](ObjectGuid const& g) { return group->IsMember(g); }))
                {
                    ReleaseMember(listing, gone); // not in the listing's group: its forced role is put back, nothing else
                    listing.members.erase(std::remove(listing.members.begin(), listing.members.end(), gone), listing.members.end());
                    LogLine("released " + BotName(gone) + " from the taken-over listing: it left the group");
                }
                ++itr;
                continue;
            }
            EndListing(listing, "the player left the group", true);
            itr = s.listings.erase(itr);
            continue;
        }
        Player* leader = ObjectAccessor::FindPlayer(listing.leader);
        Group* group = leader ? leader->GetGroup() : nullptr;
        bool const valid = leader && leader->IsInWorld() && group && group->GetGUID() == listing.group &&
            group->IsLeader(listing.leader);
        if (!valid)
        {
            EndListing(listing, "leader or group gone", true);
            itr = s.listings.erase(itr);
            continue;
        }
        bool lost = false;
        for (ObjectGuid const& member : listing.members)
        {
            Player* bot = ObjectAccessor::FindPlayer(member);
            if (!bot || !bot->IsInWorld() || bot->GetGroup() != group)
            {
                lost = true;
                break;
            }
        }
        if (lost)
        {
            EndListing(listing, "a member left", true);
            itr = s.listings.erase(itr);
            continue;
        }
        // A player who joined through a path the hook did not take over keeps his group and the listing goes.
        ObjectGuid player;
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (!BotMgr::Instance().IsBot(slot.guid))
                player = slot.guid;
        if (!player.IsEmpty())
        {
            HandOver(listing, player);
            EndListing(listing, "a player joined", false);
            itr = s.listings.erase(itr);
            continue;
        }
        if (group->GetMembersCount() != listing.members.size())
        {
            EndListing(listing, "a member left", true);
            itr = s.listings.erase(itr);
            continue;
        }
        if (leader->GetMap() && (leader->GetMap()->IsDungeon() || leader->GetMap()->IsRaid()))
        {
            EndListing(listing, "the group entered an instance", true);
            itr = s.listings.erase(itr);
            continue;
        }
        ++itr;
    }
}

void Rollback(std::vector<ObjectGuid> const& picked)
{
    for (auto itr = picked.rbegin(); itr != picked.rend(); ++itr)
        BotMgr::Instance().Ungroup(*itr);
    for (ObjectGuid const& guid : picked)
        if (Player* bot = ObjectAccessor::FindPlayer(guid))
        {
            std::string code, detail;
            h3::SetBotRole(bot, 0, code, detail);
            BotMgr::Instance().SetFree(guid, true);
        }
}

bool TryForm(Player* searcher)
{
    State& s = S();
    if (!s.enabled || s.maxListings == 0)
        return false;
    std::uint8_t const team = TeamOf(searcher);
    std::uint32_t const teamId = std::uint32_t(searcher->GetTeam());
    if (ListingRoom(CountForTeam(team), s.maxListings) == 0)
        return false;

    Activity const* activity = DungeonForLevel(searcher->GetLevel());
    if (!activity)
    {
        LogLine("no five-player dungeon activity for level " + std::to_string(searcher->GetLevel()));
        return false;
    }

    std::vector<ObjectGuid> guids = BotMgr::Instance().BotGuids();
    std::sort(guids.begin(), guids.end(), [](ObjectGuid const& left, ObjectGuid const& right)
    {
        return left.GetCounter() < right.GetCounter();
    });
    std::vector<ObjectGuid> pool;
    std::vector<lfgfill::CandidateFacts> facts;
    for (ObjectGuid const& guid : guids)
    {
        Player* bot = BotMgr::Instance().FindBot(guid);
        if (!bot || !bot->IsInWorld() || TeamOf(bot) != team || !LevelInBand(*activity, bot->GetLevel()) ||
            (bot->GetMap() && bot->GetMap()->Instanceable()))
            continue;
        pool.push_back(guid);
        facts.push_back(lfg::BotFacts(bot, teamId, false, false));
    }

    // The listing below carries every five-player dungeon whose band holds the searcher, so the crew must fit the lowest
    // of their floors: a bot more than 12 levels above any advertised dungeon would deny that party its kill XP. A server
    // with Classic.DungeonCarryXpBlock off applies no cap (0). Every crew member is filtered to the activity's own band,
    // so the lowest in-band floor always sits within 12 levels of the searcher: no exemption is needed here.
    std::uint32_t const xpMobLevel = lfg::CarryXpBlockOn() ? LowestInBandDungeonFloor(searcher->GetLevel()) : 0;
    std::vector<ObjectGuid> picked;
    std::vector<std::uint8_t> pickedRoles;
    for (std::uint8_t role : kCrewRoles)
    {
        lfgfill::Choice const choice = lfgfill::PickCandidate(facts, role, searcher->GetLevel(), teamId,
            sPlayerbotAIConfig.randomBotLftAllowRoleBorrow, xpMobLevel);
        if (choice.index < 0)
        {
            LogLine("no free " + std::string(lfgfill::RoleName(role)) + " in " + activity->name + " (level " +
                std::to_string(activity->minLevel) + "-" + std::to_string(activity->maxLevel) + ")");
            return false;
        }
        std::size_t const index = std::size_t(choice.index);
        facts[index].claimed = true;
        picked.push_back(pool[index]);
        pickedRoles.push_back(role);
    }

    // Kits first: a bot that cannot play its role stops the crew before anything is grouped.
    for (std::size_t i = 0; i < picked.size(); ++i)
    {
        Player* bot = ObjectAccessor::FindPlayer(picked[i]);
        std::string code, detail;
        if (bot && h3::SetBotRole(bot, pickedRoles[i], code, detail))
            continue;
        for (std::size_t j = 0; j < i; ++j)
            if (Player* prior = ObjectAccessor::FindPlayer(picked[j]))
            {
                std::string clear, why;
                h3::SetBotRole(prior, 0, clear, why);
            }
        return false;
    }

    ObjectGuid const leaderGuid = picked.front();
    for (std::size_t i = 1; i < picked.size(); ++i)
    {
        std::string const error = BotMgr::Instance().GroupWith(picked[i], leaderGuid);
        if (!error.empty())
        {
            Rollback(picked);
            LogLine("no bot-led listing: a picked bot could not join (" + error + ")");
            return false;
        }
    }
    Player* leader = ObjectAccessor::FindPlayer(leaderGuid);
    Group* group = leader ? leader->GetGroup() : nullptr;
    if (!leader || !leader->IsInWorld() || !group || group->GetMembersCount() != picked.size() ||
        !group->IsLeader(leaderGuid))
    {
        Rollback(picked);
        LogLine("no bot-led listing: the group did not come together");
        return false;
    }
    for (std::size_t i = 0; i < picked.size(); ++i)
        group->SetLfgRoles(picked[i], lfgfill::CoreRoleBits(pickedRoles[i]));
    group->SetLfgRoles(leaderGuid, group->GetLfgRoles(leaderGuid) | lfgfill::CoreRoleLeader);

    // The search hook does not say which activities were ticked, so the listing carries every five-player dungeon whose
    // band holds the searcher's level: whatever filter the player searched with, the group matches it.
    std::vector<std::uint32_t> activities;
    std::uint8_t minLevel = activity->minLevel;
    std::uint8_t maxLevel = activity->maxLevel;
    for (Activity const& candidate : kActivities)
    {
        if (candidate.kind != ActivityKind::Dungeon || candidate.size != 5 ||
            !LevelInBand(candidate, searcher->GetLevel()))
            continue;
        activities.push_back(ListedActivityId(candidate));
        minLevel = std::min(minLevel, candidate.minLevel);
        maxLevel = std::max(maxLevel, candidate.maxLevel);
    }
    if (activities.empty())
        activities.push_back(ListedActivityId(*activity));
    std::string const name = activities.size() == 1 ? activity->name : "Dungeon group (bots)";
    GroupFinderListings::PostBotListing(leader, 0, activities, name, "Bots looking for a group", 2);

    Listing listing;
    listing.leader = leaderGuid;
    listing.group = group->GetGUID();
    listing.activityId = activity->id;
    listing.minLevel = minLevel;
    listing.maxLevel = maxLevel;
    listing.size = activity->size;
    listing.team = team;
    listing.members = picked;
    s.listings.emplace(leaderGuid.GetCounter(), listing);

    std::string roster = "listed " + name + " for " +
        (team == 1 ? "alliance" : "horde") + ": " + leader->GetName() + " (tank)";
    for (std::size_t i = 1; i < picked.size(); ++i)
        roster += ", " + BotName(picked[i]) + " (" + lfgfill::RoleName(pickedRoles[i]) + ")";
    LogLine(roster);
    return true;
}

void Update(std::uint32_t diff)
{
    if (!EnsureConfigured())
        return;
    State& s = S();
    s.elapsedMs += diff;
    if (s.elapsedMs < 5000)
        return;
    s.elapsedMs = 0;
    if (!s.enabled)
    {
        for (auto& [key, listing] : s.listings)
            EndListing(listing, "the Group Finder fill was switched off", listing.player.IsEmpty());
        s.listings.clear();
        return;
    }
    Prune();
}

class GroupFinderWorldScript final : public WorldScript
{
public:
    GroupFinderWorldScript() : WorldScript("tortoisebots_group_finder") { }

    void OnConfigLoad(bool /*reload*/) override
    {
        LoadConfig();
    }

    void OnWorldInitialized() override
    {
        if (!engine::Built() || !BotMgr::Instance().Enabled())
            return;
        if (!engine::ConfigReady())
            sLog.outError("%s", "TortoiseBots: Group Finder: the engine configuration is not loaded; no bot lists a group until it is");
        else
            LoadConfig();
    }

    void OnUpdate(std::uint32_t diff) override
    {
        Update(diff);
    }

    void OnShutdown() override
    {
        for (auto& [key, listing] : S().listings)
            EndListing(listing, "server shutdown", true);
        S().listings.clear();
    }
};

class GroupFinderPlayerScript final : public PlayerScript
{
public:
    GroupFinderPlayerScript() : PlayerScript("tortoisebots_group_finder_player") { }

    void OnGroupFinderListing(Player* player, uint32 /*categoryId*/, std::vector<uint32> const& activities, bool listed) override
    {
        if (!IsRealPlayer(player))
            return;
        if (!listed)
        {
            lfg::CancelListingFill(player);
            return;
        }
        if (!EnsureConfigured() || !S().enabled)
            return;
        Activity const* activity = nullptr;
        for (uint32 id : activities)
            if ((activity = FindListedActivity(id)) != nullptr)
                break;
        if (!activity)
        {
            LogLine("listing by " + player->GetName() + " names no known dungeon activity; it is not filled");
            lfg::CancelListingFill(player);
            return;
        }
        if (activity->size != 5)
        {
            LogLine("listing by " + player->GetName() + " is " + activity->name + " (" + std::to_string(activity->size) +
                " players); only five-player dungeons are filled");
            // The core has already replaced the stored listing, so the previous one's fill must stop: its dungeon is
            // gone from the group, and its cap must not keep releasing bots a raid listing never named.
            lfg::CancelListingFill(player);
            return;
        }
        // Every recognized five-player activity the listing names: the fill caps its crew at the lowest floor among the
        // dungeons the player still earns kill XP in, and drops a dungeon only once the player is past its highest mob,
        // recomputed while the listing runs (#1079).
        std::vector<lfgfill::XpBand> xpBands;
        for (uint32 id : activities)
            if (Activity const* other = FindListedActivity(id))
                if (other->kind == ActivityKind::Dungeon && other->size == 5)
                    xpBands.push_back(lfgfill::XpBand{ std::uint32_t(other->minLevel), std::uint32_t(other->maxLevel) });
        lfg::ListingFill const started = lfg::StartListingFill(player, activity->id, activity->name, RoleOfPlayer(player),
            activity->size, xpBands);
        if (!started.ok)
            LogLine("listing by " + player->GetName() + " was not filled: " + started.code + " (" + started.detail + ")");
    }

    void OnGroupFinderSearch(Player* searcher) override
    {
        if (!IsRealPlayer(searcher))
            return;
        if (!EnsureConfigured() || !S().enabled)
            return;
        Prune();
        if (!HasListingFor(searcher))
            TryForm(searcher);
    }

    bool OnGroupFinderJoinRequest(Player* member, Player* applicant) override
    {
        if (!member || !applicant)
            return false;
        Group* group = member->GetGroup();
        if (!group)
            return false;
        ObjectGuid const leaderGuid = group->GetLeaderGUID();
        auto itr = S().listings.find(leaderGuid.GetCounter());
        if (itr == S().listings.end())
            return false;

        JoinFacts facts;
        facts.moduleOwned = true;
        {
            Listing const& listing = itr->second;
            Player* leader = ObjectAccessor::FindPlayer(leaderGuid);
            facts.listingLive = listing.live;
            facts.leaderInGroup = leader && leader->IsInWorld() && leader->GetGroup() == group && group->IsLeader(leaderGuid);
            facts.minLevel = listing.minLevel;
            facts.maxLevel = listing.maxLevel;
            facts.size = listing.size;
            facts.members = group->GetMembersCount();
        }
        facts.applicantOnline = applicant->GetSession() != nullptr;
        facts.applicantInWorld = applicant->IsInWorld();
        facts.applicantIsPlayer = IsRealPlayer(applicant);
        facts.applicantGrouped = applicant->GetGroup() != nullptr;
        facts.sameFaction = TeamOf(applicant) == itr->second.team;
        facts.applicantLevel = applicant->GetLevel();

        JoinRefusal const refusal = JoinRefusalFor(facts);
        if (refusal != JoinRefusal::None)
        {
            LogLine("apply by " + applicant->GetName() + " refused: " + JoinRefusalCode(refusal));
            return false;
        }
        if (!group->AddMember(applicant))
            return false;

        group->SetLfgRoles(applicant->GetGUID(), lfgfill::CoreRoleBits(RoleOfPlayer(applicant)) | lfgfill::CoreRoleLeader);
        group->ChangeLeader(applicant->GetGUID());
        HandOver(itr->second, applicant->GetGUID());
        if (Player* leader = ObjectAccessor::FindPlayer(leaderGuid))
            GroupFinderListings::RemoveBotListing(leader);
        itr->second.live = false;
        itr->second.player = applicant->GetGUID();
        std::string const who = applicant->GetName();
        std::uint32_t const activity = itr->second.activityId;
        LogLine(who + " joined the bot-led activity " + std::to_string(activity) + " and leads it");
        return true;
    }
};
} // namespace

// #1029 follow-up #5: the live listings' own members, read by the orders' spec guard (h3::RoleHeldByFeature in TbOrders.cpp);
// after a takeover, Prune drops a member that left the group, so its hold ends with its departure.
bool ListingHoldsBot(ObjectGuid const& guid)
{
    for (auto const& [key, listing] : S().listings)
        for (ObjectGuid const& member : listing.members)
            if (member == guid)
                return true;
    return false;
}

void RegisterScripts()
{
    new GroupFinderWorldScript();
    new GroupFinderPlayerScript();
}
} // namespace groupfinder
} // namespace TortoiseBots
