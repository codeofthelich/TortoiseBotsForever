// The Classic Group Finder hooks, see host/TbHostGroupFinder.h.
//
// A player's listing starts host/TbHostLfgFill.cpp's fill timer, so the missing tank, healer or damage places are filled by
// bots only after real players have had their chance to apply. A search tops up the searcher's faction with bot-led
// groups: four free pool bots in the activity's level band, listed through GroupFinderListings::PostBotListing (a silent
// listing the core shows and accepts). A player who applies to or invites a bot of such a group is put into it, becomes
// its leader and the bots follow him; the listing is removed then. The pass is cheap: one 5 s tick over the few tracked
// listings, no world scan and no per-bot work.
//
// Every change to a listing goes through the pure state machine of host/TbGroupFinderPure.h (Phase, Event, Step): a pass
// classifies what it sees into one Event, Step names the one transition, and the code below only carries that act out.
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
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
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
    std::vector<ObjectGuid> members;   // the four bots, the leader first: the roster the party's cleanup walks
    std::vector<ObjectGuid> reclaimed; // roster members whose forced role was already put back (a bot the player took back
                                       // after a deferred release): they are cleaned up, but no longer hold a role
};

// Who may hand a bot back: the listing's own party, its bot leader and the player who took the party over.
struct Owner
{
    ObjectGuid group;
    ObjectGuid leader;
    ObjectGuid player;
};

struct PendingRelease
{
    ObjectGuid member;
    Owner owner;
};

struct State
{
    bool configured = false;
    bool enabled = false;
    std::uint32_t maxListings = 2;
    std::uint32_t elapsedMs = 0;
    bool logged = false;
    bool loggedOn = false;
    std::map<std::uint64_t, Listing> listings;   // live bot-led listings, keyed by the leader bot's GUID
    std::map<std::uint64_t, Listing> takenOver;  // parties a player took over, keyed by the group's GUID (no board entry)
    std::map<std::uint64_t, PendingRelease> pending;  // releases held back, keyed by the bot's GUID
    std::set<std::uint64_t> keptParties;  // groups a listing let go of with the party intact (fill switched off), by GUID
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

// A connected player or bot that is out of the world is in transit (a far teleport waits for its acknowledgement), not gone:
// ObjectAccessor::FindPlayer hides both, so the connected lookup tells them apart.
Presence PresenceOfGuid(ObjectGuid guid)
{
    Player* player = ObjectAccessor::FindConnectedPlayer(guid);
    return PresenceOf(player != nullptr, player && player->IsInWorld());
}

// A party a player leads that the module still tracks, or one a listing let go of with the party left whole (the fill was
// switched off): a bot found in it is the player's again, never the listing's to hand back.
bool TracksParty(ObjectGuid const& group)
{
    return S().takenOver.find(group.GetCounter()) != S().takenOver.end() ||
        S().keptParties.find(group.GetCounter()) != S().keptParties.end();
}

// The taken-over listing that tracks this group, if it is still active.
Listing* TrackedListing(ObjectGuid const& group)
{
    auto itr = S().takenOver.find(group.GetCounter());
    return itr == S().takenOver.end() ? nullptr : &itr->second;
}

Owner OwnerOf(Listing const& listing)
{
    return Owner{ listing.group, listing.leader, listing.player };
}

bool OwnsMaster(Owner const& owner, ObjectGuid master)
{
    return !master.IsEmpty() && (master == owner.leader || (!owner.player.IsEmpty() && master == owner.player));
}

// Hands one bot of the listing back to the free pool. A bot that left for another party keeps it and nothing is done.
// Returns false when the hand-back cannot run yet: a battleground or battlefield raid holds the bot until the match ends,
// a far transfer needs its acknowledgement, and the free pool refuses a bot that is still grouped or mastered.
bool HandBackMember(Owner const& owner, ObjectGuid member)
{
    Player* bot = ObjectAccessor::FindPlayer(member);
    // A bot between worlds (the worldport of a battleground exit, say) has no player to look up, but its session is still
    // logged in: the release waits for the acknowledgement instead of going with a logged-out bot's.
    if (!bot || !bot->IsInWorld())
        return !BotMgr::Instance().IsBot(member);
    Group* botGroup = bot->GetGroup();
    // A battleground or battlefield raid a bot is in is none of the listing's business: it lets go of the bot when the
    // match ends, and until then the bot stays mastered to the owner the match took it from.
    if (botGroup && (botGroup->isBGGroup() || botGroup->isBFGroup()))
        return false;
    if (!botGroup)
    {
        ObjectGuid const master = BotMgr::Instance().MasterOf(member);
        if (!master.IsEmpty() && !OwnsMaster(owner, master))
            return true;   // another master now: not this listing's to hand back
        if (!master.IsEmpty())
            BotMgr::Instance().SetMaster(member, ObjectGuid::Empty);
        return BotMgr::Instance().SetFree(member, true).empty();
    }
    if (botGroup->GetGUID() != owner.group)
        return true;   // another party holds it now: that party's business, not this listing's
    // A commander can bind the bot to someone else without changing its party: BotMgr::Ungroup clears that binding with the
    // party, so a foreign master is left alone here.
    ObjectGuid const master = BotMgr::Instance().MasterOf(member);
    if (!master.IsEmpty() && !OwnsMaster(owner, master))
        return true;
    // Only the listing's own party is ungrouped: the core promotes a follower when the leader leaves, so the caller hands
    // the followers back first.
    BotMgr::Instance().Ungroup(member);
    if (!bot->GetGroup() && OwnsMaster(owner, BotMgr::Instance().MasterOf(member)))
        BotMgr::Instance().SetMaster(member, ObjectGuid::Empty);
    std::string const refusal = BotMgr::Instance().SetFree(member, true);
    if (!refusal.empty())
    {
        LogLine("left " + bot->GetName() + " where it is (" + refusal + ")");
        return false;
    }
    return true;
}

// What the listing can see of one bot it may have to hand back: the facts the pure rules judge.
ReleaseFacts FactsFor(Owner const& owner, ObjectGuid member)
{
    Player* bot = ObjectAccessor::FindPlayer(member);
    bool const inWorld = bot && bot->IsInWorld();
    Group* group = inWorld ? bot->GetGroup() : nullptr;
    bool const raidGroup = group && (group->isBGGroup() || group->isBFGroup());
    bool const listingGroup = !raidGroup && group && group->GetGUID() == owner.group;
    ObjectGuid const master = BotMgr::Instance().MasterOf(member);
    ReleaseFacts facts;
    facts.loggedIn = BotMgr::Instance().IsBot(member);
    facts.inWorld = inWorld;
    facts.raidGroup = raidGroup;
    facts.otherGroup = group && !raidGroup && !listingGroup;
    facts.otherMaster = !master.IsEmpty() && !OwnsMaster(owner, master);
    Listing* tracked = TrackedListing(owner.group);
    facts.rejoined = listingGroup && TracksParty(owner.group);   // the player took it back into his party
    facts.partyKept = facts.rejoined && !tracked;
    return facts;
}

// Puts back the role this listing forced on a bot it owns (nothing for a bot another party or master holds).
void DropForcedRole(Owner const& owner, ObjectGuid member)
{
    Player* bot = ObjectAccessor::FindPlayer(member);
    Group* botGroup = bot && bot->IsInWorld() ? bot->GetGroup() : nullptr;
    if (botGroup && !botGroup->isBGGroup() && !botGroup->isBFGroup() && botGroup->GetGUID() == owner.group)
    {
        std::string code, detail;
        h3::SetBotRole(bot, 0, code, detail);
    }
    else
    {
        std::string how;
        h3::RestoreBotRole(member, 0, how);
    }
}

// Returns one bot of an ended listing to the free pool: ownership is checked first and a bot another party or master holds is
// left entirely alone (kit included); then the role this listing forced is put back (unless it already was), then the bot is
// handed back. The listed bots are mastered to the player once he took the group over, so he owns them too. False when the
// release cannot run yet; the caller keeps it for a later pass, which hands the bot back without touching its role again.
bool ReleaseMember(Owner const& owner, ObjectGuid member, bool roleHeld)
{
    if (!ListingOwns(FactsFor(owner, member)))
        return true;
    if (roleHeld)
        DropForcedRole(owner, member);
    return HandBackMember(owner, member);
}

bool RoleReclaimed(Listing const& listing, ObjectGuid member)
{
    return std::find(listing.reclaimed.begin(), listing.reclaimed.end(), member) != listing.reclaimed.end();
}

// Keeps a release for a later pass. A bot a battleground raid holds cannot be taken out of it now, and dropping the record
// would leave it mastered to the listing's owner for good.
void QueueRelease(Owner const& owner, ObjectGuid member)
{
    S().pending[member.GetCounter()] = PendingRelease{ member, owner };
}

// One pass over a kept release: the pure rule says whether the bot may go back now, must wait or is none of ours any more.
bool TryPendingRelease(PendingRelease const& pending)
{
    ReleaseFacts const facts = FactsFor(pending.owner, pending.member);
    Listing* tracked = TrackedListing(pending.owner.group);
    ReleaseStep const step = ReleaseStepFor(facts);
    if (step == ReleaseStep::Forget)
        return true;
    if (step == ReleaseStep::Reclaim)
    {
        // Back on the roster, so the party's later cleanup (the player leaving it) hands this bot back with the others.
        // Its forced role was put back when the release first ran, so it joins the roster without holding a role: a spec
        // change on it stays allowed, and the cleanup does not rewrite its kit a second time.
        if (std::find(tracked->members.begin(), tracked->members.end(), pending.member) == tracked->members.end())
            tracked->members.push_back(pending.member);
        if (!RoleReclaimed(*tracked, pending.member))
            tracked->reclaimed.push_back(pending.member);
        return true;
    }
    if (step == ReleaseStep::Wait)
        return false;
    if (!HandBackMember(pending.owner, pending.member))
        return false;
    LogLine("released " + BotName(pending.member) + " from the listing once it could leave");
    return true;
}

void RetryPendingReleases()
{
    State& s = S();
    for (auto itr = s.pending.begin(); itr != s.pending.end();)
    {
        if (TryPendingRelease(itr->second))
            itr = s.pending.erase(itr);
        else
            ++itr;
    }
    // A kept party is only remembered while a release still waits that could meet it.
    for (auto itr = s.keptParties.begin(); itr != s.keptParties.end();)
    {
        bool const used = std::any_of(s.pending.begin(), s.pending.end(), [itr](auto const& entry)
        {
            return entry.second.owner.group.GetCounter() == *itr;
        });
        itr = used ? std::next(itr) : s.keptParties.erase(itr);
    }
}

// Followers first: removing the leader first would make the core promote one of them and the release would work on the
// wrong group.
void ReleaseBots(Listing& listing)
{
    Owner const owner = OwnerOf(listing);
    for (bool leaderPass : { false, true })
        for (ObjectGuid const& member : listing.members)
            if ((member == listing.leader) == leaderPass && !ReleaseMember(owner, member, !RoleReclaimed(listing, member)))
                QueueRelease(owner, member);
    listing.members.clear();
}

void EndListing(Listing& listing, char const* why, bool releaseBots, bool boardDown)
{
    // A taken-over listing's board entry went when the player joined; only a bot-led one still has one to remove. The core
    // keys the board by the leader's GUID and finds a connected player between worlds, so the lookup must too: a leader
    // awaiting a worldport acknowledgement still has an entry the board shows.
    ObjectGuid const owner = listing.player.IsEmpty() ? listing.leader : listing.player;
    Player* ownerPlayer = ObjectAccessor::FindConnectedPlayer(owner);
    std::string const name = ownerPlayer ? ownerPlayer->GetName() : owner.ToString();
    if (ownerPlayer && boardDown)
        GroupFinderListings::RemoveBotListing(ownerPlayer);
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

// The listing's own party. While a battleground or battlefield raid holds the player, the core sets that raid as his
// current group and keeps his party in GetOriginalGroup(); both references must name the listing's group to count.
Group* TrackedParty(Player* player, ObjectGuid const& groupGuid)
{
    if (!player)
        return nullptr;
    if (Group* group = player->GetGroup())
        if (!group->isBGGroup() && !group->isBFGroup() && group->GetGUID() == groupGuid)
            return group;
    if (Group* group = player->GetOriginalGroup())
        if (!group->isBGGroup() && !group->isBFGroup() && group->GetGUID() == groupGuid)
            return group;
    return nullptr;
}

// Why a listing ended, for the log: one line per event.
char const* EndReason(Event event)
{
    switch (event)
    {
        case Event::LeaderGone: return "leader or group gone";
        case Event::MemberLost:
        case Event::SeatCountOff: return "a member left";
        case Event::EnteredInstance: return "the group entered an instance";
        case Event::PlayerLoggedOut:
        case Event::PlayerLeftParty: return "the player left the group";
        case Event::FillSwitchedOff: return "the Group Finder fill was switched off";
        case Event::ServerShutdown: return "server shutdown";
        default: return "ended";
    }
}

// Ends a listing as the table says: the bots go back to the pool only when the act is EndRelease.
void EndByTable(Listing& listing, Phase phase, Event event)
{
    Transition const step = Step(phase, event);
    if (step.act == Act::EndKeep)
    {
        S().keptParties.insert(listing.group.GetCounter());   // its pending releases must still know the party is whole
        // The party stays whole but the listing's hold on its bots ends: the roles it forced go back, for bots it still owns.
        Owner const owner = OwnerOf(listing);
        for (ObjectGuid const& member : listing.members)
            if (!RoleReclaimed(listing, member) && ListingOwns(FactsFor(owner, member)))
                DropForcedRole(owner, member);
    }
    EndListing(listing, EndReason(event), step.act == Act::EndRelease, TakesBoardDown(phase, step));
}

// A player leads the bot-led party now: the bots follow him, the board entry goes (its key goes with it, so that bot may lead
// a new listing) and the party is tracked by its group instead.
void BeginTakeover(std::map<std::uint64_t, Listing>::iterator itr, ObjectGuid player)
{
    State& s = S();
    HandOver(itr->second, player);
    if (Player* leader = ObjectAccessor::FindConnectedPlayer(itr->second.leader))
        GroupFinderListings::RemoveBotListing(leader);
    itr->second.live = false;
    itr->second.player = player;
    Listing taken = std::move(itr->second);
    s.listings.erase(itr);
    s.takenOver[taken.group.GetCounter()] = std::move(taken);
}

// The one takeover operation behind every path into TakenOver (the join hook and the prune pass that finds a player the hook
// did not take): the player must be in the world and a member of the listing's own group, and must lead it once the transfer is
// made. Only then are the bots rebound, the board entry taken down and the party recorded; a transfer that did not stick leaves
// the listing Listed and nothing recorded, so no party is ever tracked for teardown without its player leading it.
bool TakeOverParty(std::map<std::uint64_t, Listing>::iterator itr, Group* group, Player* player)
{
    TakeoverFacts facts;
    facts.inWorld = player && player->IsInWorld();
    facts.inListingGroup = facts.inWorld && group && group->GetGUID() == itr->second.group &&
        group->IsMember(player->GetGUID());
    facts.leads = false;
    if (facts.inWorld && facts.inListingGroup)
    {
        group->SetLfgRoles(player->GetGUID(), lfgfill::CoreRoleBits(RoleOfPlayer(player)) | lfgfill::CoreRoleLeader);
        if (!group->IsLeader(player->GetGUID()))
            group->ChangeLeader(player->GetGUID());
        facts.leads = group->IsLeader(player->GetGUID());
    }
    if (!TakeoverMayBegin(facts))
        return false;
    BeginTakeover(itr, player->GetGUID());
    return true;
}

// The tick over a Listed party: classify, then carry out the table's transition.
void PruneListed(std::map<std::uint64_t, Listing>::iterator& itr)
{
    State& s = S();
    Listing& listing = itr->second;
    Player* leader = ObjectAccessor::FindConnectedPlayer(listing.leader);
    ListedFacts facts;
    facts.leader = PresenceOf(leader != nullptr, leader && leader->IsInWorld());
    Group* group = facts.leader == Presence::Present ? leader->GetGroup() : nullptr;
    facts.leaderLeadsGroup = group && group->GetGUID() == listing.group && group->IsLeader(listing.leader);
    ObjectGuid player;
    if (facts.leader == Presence::Present && facts.leaderLeadsGroup)
    {
        for (ObjectGuid const& member : listing.members)
        {
            Player* bot = ObjectAccessor::FindConnectedPlayer(member);
            if (!bot || !group->IsMember(member) || (bot->IsInWorld() && bot->GetGroup() != group))
                facts.memberLost = true;
            else if (!bot->IsInWorld())
                facts.memberInTransit = true;
        }
        // A player who joined through a path the hook did not take over leads the party now.
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (!BotMgr::Instance().IsBot(slot.guid))
                player = slot.guid;
        facts.playerInGroup = !player.IsEmpty();
        facts.seatCountOff = group->GetMembersCount() != listing.members.size();
        facts.inInstance = leader->GetMap() && (leader->GetMap()->IsDungeon() || leader->GetMap()->IsRaid());
    }
    Event const event = ClassifyListed(facts);
    Transition const step = Step(Phase::Listed, event);
    if (step.act == Act::Takeover)
    {
        std::string const who = BotName(player);
        auto const next = std::next(itr);   // a taken-over listing leaves this map
        if (TakeOverParty(itr, group, ObjectAccessor::FindPlayer(player)))
            LogLine(who + " is in the bot-led group and leads it");
        itr = next;   // not done (the player is between worlds, say): still Listed, the next pass tries again
        return;
    }
    if (step.next == Phase::Ended)
    {
        EndByTable(listing, Phase::Listed, event);
        itr = s.listings.erase(itr);
        return;
    }
    ++itr;
}

// The tick over a TakenOver party. His group, not the bot leader's: the player may have removed that bot, which no longer
// names the group. While a battleground raid holds him the core keeps the party in GetOriginalGroup(), and while he is between
// worlds nothing is judged at all: only a player in the world who is in neither group, or who logged out, ends it.
void PruneTakenOver(std::map<std::uint64_t, Listing>::iterator& itr)
{
    State& s = S();
    Listing& listing = itr->second;
    Player* player = ObjectAccessor::FindConnectedPlayer(listing.player);
    TakenFacts facts;
    facts.player = PresenceOf(player != nullptr, player && player->IsInWorld());
    Group* group = nullptr;
    std::vector<ObjectGuid> departed;
    if (facts.player == Presence::Present)
    {
        group = TrackedParty(player, listing.group);
        facts.inParty = group && group->IsMember(listing.player);
        if (facts.inParty)
        {
            departed = DepartedMembers(listing.members, [group](ObjectGuid const& g) { return group->IsMember(g); });
            facts.botLeft = !departed.empty();
        }
    }
    Event const event = ClassifyTakenOver(facts);
    Transition const step = Step(Phase::TakenOver, event);
    if (step.act == Act::ReleaseDeparted)
    {
        Owner const owner = OwnerOf(listing);
        for (ObjectGuid const& gone : departed)
        {
            // Not in the listing's group: its forced role is put back, nothing else. A battleground raid may hold it.
            if (ReleaseMember(owner, gone, !RoleReclaimed(listing, gone)))
                LogLine("released " + BotName(gone) + " from the taken-over listing: it left the group");
            else
                QueueRelease(owner, gone);
            listing.members.erase(std::remove(listing.members.begin(), listing.members.end(), gone), listing.members.end());
            listing.reclaimed.erase(std::remove(listing.reclaimed.begin(), listing.reclaimed.end(), gone), listing.reclaimed.end());
        }
    }
    if (step.next == Phase::Ended)
    {
        EndByTable(listing, Phase::TakenOver, event);
        itr = s.takenOver.erase(itr);
        return;
    }
    ++itr;
}

// Removes listings whose leader, group or members are gone, or which entered an instance without the hook seeing the
// player; a party a player took over is watched by its group until he leaves it. Kept releases are retried first.
void Prune()
{
    State& s = S();
    RetryPendingReleases();
    for (auto itr = s.listings.begin(); itr != s.listings.end();)
        PruneListed(itr);
    for (auto itr = s.takenOver.begin(); itr != s.takenOver.end();)
        PruneTakenOver(itr);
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

    Listing listing;
    listing.leader = leaderGuid;
    listing.group = group->GetGUID();
    listing.activityId = activity->id;
    listing.minLevel = minLevel;
    listing.maxLevel = maxLevel;
    listing.size = activity->size;
    listing.team = team;
    listing.members = picked;
    // The leader's key must be free before the board shows the crew: a listing the module cannot track would take applies
    // it cannot answer, and a second crew under the same leader would stay invisible to pruning and the faction bound.
    bool registered = false;
    if (Step(s.listings.count(leaderGuid.GetCounter()) ? Phase::Listed : Phase::Ended, Event::RelistAttempt).act != Act::Refuse)
        registered = s.listings.emplace(leaderGuid.GetCounter(), listing).second;
    if (!registered)
    {
        Rollback(picked);
        LogLine("no bot-led listing: the leader's key is still taken");
        return false;
    }
    GroupFinderListings::PostBotListing(leader, 0, activities, name, "Bots looking for a group", 2);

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
            EndByTable(listing, Phase::Listed, Event::FillSwitchedOff);
        for (auto& [key, listing] : s.takenOver)
            EndByTable(listing, Phase::TakenOver, Event::FillSwitchedOff);
        s.listings.clear();
        s.takenOver.clear();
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
            EndByTable(listing, Phase::Listed, Event::ServerShutdown);
        for (auto& [key, listing] : S().takenOver)
            EndByTable(listing, Phase::TakenOver, Event::ServerShutdown);
        S().listings.clear();
        S().takenOver.clear();
        S().pending.clear();
        S().keptParties.clear();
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
        if (Step(Phase::Listed, Event::PlayerApplied).act != Act::Takeover)
            return false;

        JoinFacts facts;
        facts.moduleOwned = true;
        {
            Listing const& listing = itr->second;
            Player* leader = ObjectAccessor::FindPlayer(leaderGuid);
            facts.listingLive = listing.live;
            facts.leaderInGroup = leader && leader->IsInWorld() && leader->GetGroup() == group &&
                group->GetGUID() == listing.group && group->IsLeader(leaderGuid);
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

        std::string const who = applicant->GetName();
        std::uint32_t const activity = itr->second.activityId;
        // The bot's key goes with the board entry: that bot is a free bot again and may lead a new listing, which a
        // leftover entry would hide from applies and pruning. The party is tracked by its group instead.
        if (!TakeOverParty(itr, group, applicant))
        {
            // He is in the group but does not lead it: the listing stays Listed and the next prune pass takes him over.
            LogLine(who + " joined the bot-led activity " + std::to_string(activity) + " but the leadership did not pass");
            return true;
        }
        LogLine(who + " joined the bot-led activity " + std::to_string(activity) + " and leads it");
        return true;
    }
};
} // namespace

// #1029 follow-up #5: the live listings' own members, read by the orders' spec guard (h3::RoleHeldByFeature in TbOrders.cpp);
// after a takeover, Prune drops a member that left the group, so its hold ends with its departure.
bool ListingHoldsBot(ObjectGuid const& guid)
{
    auto const holds = [&guid](Listing const& listing)
    {
        return std::find(listing.members.begin(), listing.members.end(), guid) != listing.members.end() &&
            !RoleReclaimed(listing, guid);
    };
    for (auto const& [key, listing] : S().listings)
        if (holds(listing))
            return true;
    for (auto const& [key, listing] : S().takenOver)
        if (holds(listing))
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
