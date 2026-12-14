// BG1 (BATTLEGROUNDS-SPEC.md, rounds BG1 and decisions D4/D5/D6/D11), see host/bg/TbBgQueue.h. World thread only.
//
// The module never touches a queue structure: a bot is queued through WorldSession::JoinBattlegroundQueue, answers an invitation
// through HandleBattleFieldPortOpcode, leaves through Player::LeaveBattleground and is taken out of a queue with the same
// BattlegroundQueue::RemovePlayer + RemoveBattlegroundQueueId pair the core uses. A new instance is only ever started by the core;
// WorldScript::CanCreateBattleground merely answers whether it may start it yet. The decisions are the pure headers under
// ai/playerbot/policy/bg/ (tested by forever/tools/test_bg*_policy.cpp).
#include "host/bg/TbBgQueue.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "host/bg/TbBgAb.h"
#include "host/bg/TbBgAv.h"
#include "host/bg/TbBgMapData.h"
#include "host/bg/TbBgObjective.h"
#include "host/bg/TbBgWsg.h"
#include "TbBotMgr.h"

#include "ai/playerbot/policy/bg/BgHealerPolicy.h"
#include "ai/playerbot/policy/bg/BgIds.h"
#include "ai/playerbot/policy/bg/BgJoinLeavePolicy.h"
#include "ai/playerbot/policy/bg/BgLimits.h"
#include "ai/playerbot/policy/bg/BgMakeRoomPolicy.h"
#include "ai/playerbot/policy/bg/BgQueuePolicy.h"
#include "runtime/policy/pvp/HumanBgDemandPolicy.h"

#include "Battleground.h"
#include "BattlegroundMgr.h"
#include "BattlegroundPackets.h"
#include "BattlegroundScore.h"
#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "DB2Stores.h"
#include "GameTime.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "MiscPackets.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Random.h"
#include "ScriptMgr.h"
#include "StringFormat.h"
#include "World.h"
#include "WorldSession.h"
#include "WorldStateMgr.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "host/run/TbRun.h"
#endif

namespace TortoiseBots
{
namespace bg
{
namespace
{

ObjectGuid PlayerGuidOf(std::uint64_t guid)
{
    return ObjectGuid::Create<HighGuid::Player>(std::uint32_t(guid));
}

std::uint32_t NowMs()
{
    return GameTime::GetGameTimeMS();
}

// A bot a live dungeon run drives: a queued free bot a run took leaves the queue (D5). Runs exist only in the engine build.
bool InRun(ObjectGuid guid)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    for (run::RunRec* rec : run::All())
    {
        if (!rec || rec->stopped || rec->run.state == DungeonRun::State::Done)
            continue;
        if (rec->leader == guid || rec->bound.count(guid) != 0)
            return true;
    }
#else
    (void)guid;
#endif
    return false;
}

// One bot the module is following through a queue or a match.
struct Track
{
    std::string name;
    std::uint32_t listId = 0;
    std::uint32_t bracket = 0;          // the core's bracket id the bot queued in
    bool weQueued = false;              // the module queued it (only those are cleaned out of a queue)
    bool ours = false;                  // a bot the module holds for a battleground (D9 caps): a free bot it queued or accepted
    // The autonomous seeder queued it for a bot-only match: its invitation does not wait for a human (there is none) and its
    // queue entry is not an orphan waiting for a human's bucket.
    bool autonomous = false;
    ObjectGuid follower;                // a bound bot's human: its master, or the group leader that queued its group
    ObjectGuid masterAtQueue;           // the master when the group queued it: a later unbind ends the bot's queue entry
    std::vector<ObjectGuid> serves;     // the humans whose queue the module queued this bot for (D9: its reservation)
    bool invited = false;
    std::uint32_t inviteDueMs = 0;
    std::uint32_t inviteDeadlineMs = 0; // the core's RemoveInviteTime for this invitation
    std::uint32_t invitedAtMs = 0;
    std::uint32_t queuedAtMs = 0;
    bool inside = false;
    std::uint32_t instance = 0;
    std::uint32_t insideSinceMs = 0;
    std::uint32_t leaveDueMs = 0;       // STATUS_WAIT_LEAVE: when the 10-30 s roll is up
    bool leaving = false;               // a LeaveBattleground was sent for this stay
    bool havePos = false;
    float x = 0, y = 0, z = 0;
    std::uint32_t lastMoveMs = 0;
    bool released = false;              // the release (CMSG_REPOP_REQUEST) was sent for this death
    std::uint32_t healerRetryMs = 0;    // the next walk to a spirit healer out of queue range
    std::uint32_t healerWaitSinceMs = 0;    // the first second the core held this bot in its healer's resurrect queue
    std::uint32_t ghostSinceMs = 0;         // the first second of this death as a settled ghost (not porting); 0 = alive
    std::uint32_t orphanSinceMs = 0;    // first look with no human in its bucket; 0 = a human is (or was just) waiting
    std::uint32_t masterAbsentSinceMs = 0;  // a bound bot inside: first look with its master not in the instance
};

struct BgEvent
{
    std::uint32_t seq = 0;
    std::uint32_t atMs = 0;
    std::string kind;
    std::string bot;
    std::string map;
    std::string team;
    std::uint32_t instance = 0;
    std::int32_t flag = -1;
    std::int32_t node = -1;
    std::string why;
};

struct Deficit
{
    std::uint32_t sinceMs = 0;
    bool told = false;
};

struct State
{
    bool configured = false;
    bool enabled = false;
    bool mapOn[4] = { true, true, false, false };   // index 0 = WSG, 1 = AB, 2 = AV, 3 = random (BgMapKind - 1); off unless listed
    bool fillHumanQueues = true;
    bool autonomous = false;
    bool makeRoomForPlayers = true;
    std::uint32_t autonomousMaxInstances = 1;   // Bg.AutonomousMaxInstances, clamped below maxInstances
    std::uint32_t minPerTeam = 5;
    std::uint32_t avMinPerTeam = 10;
    bool avTactics = false;                  // R2: TortoiseBots.Bg.Av.Tactics, the Alterac Valley objective layer
    std::uint32_t maxInstances = 2;
    std::uint32_t maxBots = 50;
    std::uint32_t maxMinutes = 45;
    std::uint32_t accMs = 0;
    std::uint32_t fillAccMs = 0;
    bool makeRoomRetry = false;
    std::set<std::pair<std::uint32_t, std::uint32_t>> madeRoom;
    std::unordered_map<std::uint64_t, Track> bots;
    std::deque<BgEvent> events;
    std::uint32_t nextSeq = 1;
    std::map<std::uint64_t, Deficit> deficits;
};

State& S()
{
    static State state;
    return state;
}

// A map this round plays: its data loaded AND Bg.Maps lists it. Every map's data loads at boot, so `enabled` alone would queue
// AV and answer its invitations on a server that never listed it.
//
// The random entry is one more: the core picks the map of the match, not the module, so the queue is played only when every map
// of the core's list is in Bg.Maps too. One unlisted map would hand a match to a map the fill never queued for.
std::string RandomMapsMissing(BgMapInfo const& random)
{
    for (std::uint32_t mapId : random.randomMaps)
    {
        BgMapInfo const* map = BgMapByMapId(mapId);
        int const slot = map ? int(map->kind) - 1 : -1;
        if (!map || slot < 0 || slot >= int(std::size(S().mapOn)) || !S().mapOn[slot])
            return (map ? std::string(map->name) : "map " + std::to_string(mapId)) + " not in Bg.Maps";
    }
    return "";
}

bool RandomMapsListed(BgMapInfo const& random)
{
    return RandomMapsMissing(random).empty();
}

BgMapInfo const* PlayedMap(std::uint32_t listId)
{
    BgMapInfo const* map = BgMapByList(listId);
    if (!map || !map->enabled || map->kind == BgMapKind::None)
        return nullptr;
    if (map->kind == BgMapKind::Random && !RandomMapsListed(*map))
        return nullptr;
    int const slot = int(map->kind) - 1;
    if (slot < 0 || slot >= int(std::size(S().mapOn)) || !S().mapOn[slot])
        return nullptr;
    return map;
}

std::uint64_t DeficitKey(std::uint32_t listId, std::uint32_t bracket, std::uint32_t side)
{
    return (std::uint64_t(listId) << 40) | (std::uint64_t(bracket) << 8) | side;
}

char const* TeamWord(Team team)
{
    return team == ALLIANCE ? "alliance" : "horde";
}

char const* StatusWord(std::int32_t status)
{
    switch (status)
    {
        case 1: return "wait-queue";
        case 2: return "wait-join";
        case 3: return "in-progress";
        case 4: return "wait-leave";
        default: return "none";
    }
}

std::string LevelRange(std::uint32_t mapId, std::uint32_t level)
{
    PVPDifficultyEntry const* entry = DB2Manager::GetBattlegroundBracketByLevel(mapId, level);
    if (!entry)
        return "-";
    return std::to_string(entry->MinLevel) + "-" + std::to_string(entry->MaxLevel);
}

void LogEventImpl(char const* kind, Track const& track, char const* why, char const* team = "", std::uint32_t instance = 0,
                  std::int32_t flag = -1, std::int32_t node = -1)
{
    State& s = S();
    BgEvent event;
    event.seq = s.nextSeq++;
    event.atMs = NowMs();
    event.kind = kind;
    event.bot = track.name;
    event.map = BgMapName(track.listId);
    event.team = team;
    event.instance = instance ? instance : track.instance;
    event.flag = flag;
    event.node = node;
    event.why = why ? why : "";
    s.events.push_back(std::move(event));
    while (s.events.size() > 1024)
        s.events.pop_front();
}

void LogEvent(char const* kind, Track const& track, char const* why, char const* team = "", std::uint32_t instance = 0,
              std::int32_t flag = -1, std::int32_t node = -1)
{
    LogEventImpl(kind, track, why, team, instance, flag, node);
}

std::string EventLine(BgEvent const& event)
{
    std::string const flag = event.flag >= 0 ? std::to_string(event.flag) : "-";
    std::string const node = event.node >= 0 ? std::to_string(event.node) : "-";
    return Trinity::StringFormat("bg event seq={} t={} kind={} bot={} map={} team={} instance={} flag={} node={} why={}",
        event.seq, event.atMs / 1000, event.kind, event.bot, event.map, event.team, event.instance, flag, node, event.why);
}

std::uint32_t TeamIndex(Team team)
{
    return team == ALLIANCE ? 0 : 1;
}

std::uint32_t SideTeam(std::uint32_t side)
{
    return side == 0 ? TEAM_ALLIANCE : TEAM_HORDE;
}

BattlegroundQueueTypeId QueueIdOf(std::uint32_t listId)
{
    return BattlegroundMgr::BGQueueTypeId(uint16(listId), BattlegroundQueueIdType::Battleground, false, 0);
}

// The list a match was created for. Inside a random pick the battleground's type is the picked map's list id (CreateNewBattleground
// builds the instance from the picked template), while the queue id stays the random list (Battleground.h:279); every queue,
// bracket and cap the module holds keys on the queue the bot joined, so comparisons and track assignments read this.
std::uint32_t MatchListId(Battleground const* bg)
{
    return bg->GetQueueID().BattlemasterListId;
}

// The humans a module-queued bot waits for are all in a match of this list already: inside it, or invited to it in the core's
// queue. The entry is then a leftover the core fills that match from, not a reservation for the next one.
bool DemandInInstance(std::vector<ObjectGuid> const& humans, std::uint32_t listId)
{
    if (humans.empty())
        return false;
    BattlegroundQueueTypeId const queueId = QueueIdOf(listId);
    for (ObjectGuid const human : humans)
    {
        Player* player = ObjectAccessor::FindConnectedPlayer(human);
        if (!player)
            return false;
        Battleground* battleground = player->GetBattleground();
        if (battleground && battleground->isBattleground() && MatchListId(battleground) == listId)
            continue;
        if (player->GetBattlegroundQueueIndex(queueId) >= PLAYER_MAX_BATTLEGROUND_QUEUES)
            return false;
        GroupQueueInfo info{};
        if (!sBattlegroundMgr->GetBattlegroundQueue(queueId).GetPlayerGroupInfoData(human, &info) ||
            !info.IsInvitedToBGInstanceGUID)
            return false;
    }
    return true;
}

// D9: the caps count every bot the module holds (queued, invited, inside), each match once. Reading only `InBattleground()` let
// one 5 s pass queue a match's worth of bots while both caps still read 0 used; counting an invited bot's bucket next to its
// instance made one match two.
std::vector<BgTrackFact> TrackFacts()
{
    std::vector<BgTrackFact> facts;
    facts.reserve(S().bots.size());
    for (auto const& [guid, track] : S().bots)
    {
        if (!track.ours)
            continue;                                   // a bound bot's group queue entry is its human's, not the module's
        BgTrackFact fact;
        fact.listId = track.listId;
        fact.bracket = track.bracket;
        fact.instance = track.instance;
        if (track.inside)
            fact.state = BgTrackState::Inside;
        else if (track.invited)
            fact.state = BgTrackState::Invited;
        else
        {
            fact.state = BgTrackState::Queued;
            fact.demandPlaced = DemandInInstance(track.serves, track.listId);
        }
        facts.push_back(fact);
    }
    // A bot inside a battleground the module never queued (normal play has none) still counts.
    for (ObjectGuid const guid : BotMgr::Instance().BotGuids())
    {
        if (S().bots.count(guid.GetCounter()))
            continue;
        Player* player = BotMgr::Instance().FindBot(guid);
        if (!player || !player->InBattleground())
            continue;
        Battleground* battleground = player->GetBattleground();
        if (!battleground || !battleground->isBattleground())
            continue;
        BgTrackFact fact;
        fact.listId = MatchListId(battleground);
        fact.bracket = std::uint32_t(battleground->GetBracketId());
        fact.instance = battleground->GetInstanceID();
        fact.state = BgTrackState::Inside;
        facts.push_back(fact);
    }
    return facts;
}

BgQueueCaps CapsOfCurrentWorld()
{
    return BgCapsOfTracks(TrackFacts(), S().maxInstances, S().maxBots);
}

void FillFacts(Player* player, BgMapInfo const* map, PVPDifficultyEntry const* bracket, BgQueueCaps const& caps,
               BgQueueFacts& facts)
{
    facts.pool = BotMgr::Instance().IsPoolBot(player->GetGUID());
    facts.free = BotMgr::Instance().IsFreeBot(player->GetGUID());
    facts.alive = player->IsAlive();
    facts.inBattleground = player->InBattleground();
    facts.inQueue = player->InBattlegroundQueue();
    facts.inLfg = player->isUsingLfg();
    facts.inRun = InRun(player->GetGUID());
    facts.deserter = player->IsDeserter();
    facts.inCombat = player->IsInCombat();
    facts.caps = caps;
    if (map && bracket && map->mapId)
    {
        PVPDifficultyEntry const* own = DB2Manager::GetBattlegroundBracketByLevel(map->mapId, player->GetLevel());
        facts.inBracket = own && own->GetBracketId() == bracket->GetBracketId();
    }
    else
        facts.inBracket = false;
}

// The bracket entry of a queued bot, read again from its level (the core does the same when it accepts an invite).
PVPDifficultyEntry const* BracketOf(BgMapInfo const* map, Player* player)
{
    if (!map || !map->mapId)
        return nullptr;
    return DB2Manager::GetBattlegroundBracketByLevel(map->mapId, player->GetLevel());
}

bool SendPort(Player* player, std::uint32_t listId, bool accept)
{
    WorldSession* session = player->GetSession();
    if (!session)
        return false;
    BattlegroundQueueTypeId const queueId =
        BattlegroundMgr::BGQueueTypeId(uint16(listId), BattlegroundQueueIdType::Battleground, false, 0);
    std::uint32_t const slot = player->GetBattlegroundQueueIndex(queueId);
    if (slot >= PLAYER_MAX_BATTLEGROUND_QUEUES)
        return false;
    WorldPackets::Battleground::BattlefieldPort packet{ WorldPacket(CMSG_BATTLEFIELD_PORT) };
    packet.Ticket.RequesterGuid = player->GetGUID();
    packet.Ticket.Id = slot;
    packet.Ticket.Type = WorldPackets::LFG::RideType::Battlegrounds;
    packet.Ticket.Time = player->GetBattlegroundQueueJoinTime(queueId);
    packet.AcceptedInvite = accept;
    session->HandleBattleFieldPortOpcode(packet);
    return true;
}

// D5: the core's own pair, as BattleGroundHandler.cpp:575-582 does it, on every slot the bot holds for `listId`. The queue is
// re-evaluated at once: the removed group must not stay matched into a selection pool.
bool RemoveQueueSlots(Player* player, std::uint32_t listId, std::uint32_t bracket)
{
    bool removed = false;
    for (std::uint8_t i = 0; i < PLAYER_MAX_BATTLEGROUND_QUEUES; ++i)
    {
        BattlegroundQueueTypeId const queueId = player->GetBattlegroundQueueTypeId(i);
        if (queueId == BATTLEGROUND_QUEUE_NONE || queueId.BattlemasterListId != listId)
            continue;
        sBattlegroundMgr->GetBattlegroundQueue(queueId).RemovePlayer(player->GetGUID(), true);
        player->RemoveBattlegroundQueueId(queueId);
        removed = true;
    }
    sBattlegroundMgr->ScheduleQueueUpdate(0, QueueIdOf(listId), BattlegroundBracketId(bracket));
    return removed;
}

void RemoveFromQueue(Player* player, Track& track)
{
    RemoveQueueSlots(player, track.listId, track.bracket);
    track.leaving = true;
}

// The bot's own queue state for one map. A bot keeps up to PLAYER_MAX_BATTLEGROUND_QUEUES slots and its track remembers only the
// last one, so a queue looked up from the tracked id alone would miss a slot an earlier group join left behind.
bool HoldsQueueSlot(Player* player, std::uint32_t listId)
{
    return player->GetBattlegroundQueueIndex(QueueIdOf(listId)) < PLAYER_MAX_BATTLEGROUND_QUEUES;
}

// The queue record says an invitation for `listId` is in flight: the bot must decline it through the core instead of just
// dropping the slot, or the core keeps offering an instance the round no longer plays.
bool QueueInvited(Player* player, std::uint32_t listId)
{
    GroupQueueInfo info{};
    return sBattlegroundMgr->GetBattlegroundQueue(QueueIdOf(listId)).GetPlayerGroupInfoData(player->GetGUID(), &info) &&
        info.IsInvitedToBGInstanceGUID != 0;
}

// The queue a bot's invitation is for. The core's invite hook names the battleground's own type, which inside a random match is
// the picked map (CreateNewBattleground), not the random queue the bot joined; the bot's own queue record holds that queue id.
BattlegroundQueueTypeId InvitedQueueType(Player* player, std::uint32_t instance)
{
    for (std::uint8_t i = 0; i < PLAYER_MAX_BATTLEGROUND_QUEUES; ++i)
    {
        BattlegroundQueueTypeId const queueId = player->GetBattlegroundQueueTypeId(i);
        if (queueId == BATTLEGROUND_QUEUE_NONE)
            continue;
        GroupQueueInfo info{};
        if (sBattlegroundMgr->GetBattlegroundQueue(queueId).GetPlayerGroupInfoData(player->GetGUID(), &info) &&
            info.IsInvitedToBGInstanceGUID == instance)
            return queueId;
    }
    return BATTLEGROUND_QUEUE_NONE;
}

// The bracket a bot's slot for `listId` sits in: its own level bracket on that map, or `fallback` when the map's data is not
// loaded (there is no queue to re-evaluate then either).
std::uint32_t BracketOfSlot(Player* player, std::uint32_t listId, std::uint32_t fallback)
{
    PVPDifficultyEntry const* bracket = BracketOf(BgMapByList(listId), player);
    return bracket ? std::uint32_t(bracket->GetBracketId()) : fallback;
}

// A bucket the pool cannot bring to the core's minimum, or that the shared bot cap cannot pay for, keeps no module reservation:
// the bots go back to the pool for a queue that can still form. Only the fill's own waiting bots are taken back; an invited bot
// already has an instance that exists, and a leftover whose humans are inside the running match stays for its free-slot fill, as
// the caps count treats it. `perSide` limits the take to a side's waiting margin, which is what a cap lowered under the bucket's
// reservations may take back; null takes every waiting reservation of the bucket. `autonomousOnly` limits the take to the
// bot-only seeder's entries, so the seeder never returns a human-fill reservation. A track whose queue entry is gone is dropped at
// once (TickBots would erase it on its next pass), so the caps the rest of this fill pass reads no longer count a bot that holds
// nothing.
void ReleaseBucketReservations(std::uint32_t listId, std::uint32_t bracket, char const* why,
    std::uint32_t const perSide[2] = nullptr, bool autonomousOnly = false)
{
    std::uint32_t take[2] = { perSide ? perSide[0] : std::numeric_limits<std::uint32_t>::max(),
        perSide ? perSide[1] : std::numeric_limits<std::uint32_t>::max() };
    std::vector<ObjectGuid> release;
    for (auto const& [guid, track] : S().bots)
    {
        if (track.inside || track.invited || !track.ours || !track.weQueued)
            continue;
        if (autonomousOnly && !track.autonomous)
            continue;
        if (track.listId != listId || track.bracket != bracket || DemandInInstance(track.serves, listId))
            continue;
        Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        if (!player)
            continue;
        std::uint32_t const side = TeamIndex(player->GetTeam());
        if (!take[side])
            continue;
        --take[side];
        release.push_back(PlayerGuidOf(guid));
    }
    for (ObjectGuid const guid : release)
    {
        Player* player = BotMgr::Instance().FindBot(guid);
        auto found = S().bots.find(guid.GetCounter());
        if (!player || found == S().bots.end())
            continue;
        Track& track = found->second;
        if (!RemoveQueueSlots(player, track.listId, track.bracket))
            continue;
        LogEvent("leave", track, why, TeamWord(player->GetTeam()));
        TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} leaves the {} queue ({})", player->GetName(), BgMapName(listId), why);
        S().bots.erase(found);
    }
}

// `Bg.Maps` lost a map on `.reload config`: every bot slot queued for it is drained through the core's own calls instead of
// waiting for a match, or taking an invitation, that the round would not answer once the map is off. The bot's own queue slots
// decide, never the single list id its track kept: a bot holds up to PLAYER_MAX_BATTLEGROUND_QUEUES slots and a later group join
// overwrites the tracked one, so a bot a human queued for the dropped map and then for another still leaves the dropped map's
// entry (and answers its invitation) while the other queue stays. Every bot is looked at, also one the module tracks not at all
// (queued while the module was off) and one already inside another map's match.
void DrainMap(std::uint32_t listId)
{
    for (ObjectGuid const guid : BotMgr::Instance().BotGuids())
    {
        Player* player = BotMgr::Instance().FindBot(guid);
        if (!player)
            continue;
        // A bot inside the dropped map's own match keeps playing: that slot is the match the core holds until it leaves. A slot
        // for the dropped map while it plays another map is a secondary queue the core left behind on entry, and goes.
        Battleground* const active = player->InBattleground() ? player->GetBattleground() : nullptr;
        std::uint32_t const insideListId = active && active->isBattleground() ? MatchListId(active) : 0;
        if (BgDrainKeepsActiveMatch(insideListId, listId))
            continue;
        bool const invited = QueueInvited(player, listId);
        if (!invited && !HoldsQueueSlot(player, listId))
            continue;
        auto const found = S().bots.find(guid.GetCounter());
        // Only a track that follows this map owns the drained state; a slot kept under another map's track leaves that track and
        // its queue alone.
        bool const own = found != S().bots.end() && found->second.listId == listId;
        std::uint32_t const bracket =
            BracketOfSlot(player, listId, found == S().bots.end() ? 0 : found->second.bracket);
        bool removed = false;
        if (invited)
        {
            // The core's own decline removes the queue entry and re-schedules the queue; a missing slot leaves it to the pair.
            if (SendPort(player, listId, false))
                removed = true;
            else
                removed = RemoveQueueSlots(player, listId, bracket);
        }
        else
            removed = RemoveQueueSlots(player, listId, bracket);
        if (!removed)
            continue;
        if (own)
        {
            Track& track = found->second;
            track.leaving = true;
            track.invited = false;
            track.inviteDeadlineMs = 0;
            track.invitedAtMs = 0;
        }
        // The event names the map that was left, not the one another slot of the same bot may still wait in.
        Track left;
        if (found != S().bots.end())
            left = found->second;
        else
            left.name = player->GetName();
        left.listId = listId;
        left.instance = 0;
        LogEvent("leave", left, "map-off", TeamWord(player->GetTeam()));
        TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} leaves the {} queue (Bg.Maps no longer lists it)", player->GetName(),
            BgMapName(listId));
    }
}

// The area spirit healer in reach the core's wave will accept this bot at: alive, of the bot's own team (the wave's
// IsValidAssistTarget refuses the other team), nearest first. A guide the core already holds this bot in is kept while it is
// inside the queue range, so a second guide of the same graveyard cannot take the queue over every second.
Creature* UsableHealer(Player* player)
{
    std::list<Creature*> creatures;
    FindCreatureOptions options;
    options.IsAlive = FindCreatureAliveState::Alive;
    player->GetCreatureListWithOptionsInGrid(creatures, kSpiritHealerSearchYd, options);
    ObjectGuid const queued = player->GetSpiritHealerGUID();
    Creature* nearest = nullptr;
    float nearestYd = 0;
    for (Creature* creature : creatures)
    {
        if (!creature || !creature->IsAreaSpiritHealer() || player->IsHostileTo(creature))
            continue;
        // The core's own queue handler checks the stored GUID and the distance only; a healer of the other team would take
        // the request but the wave's assist check then skips the bot for good.
        float const yd = player->GetDistance(creature);
        if (queued == creature->GetGUID() && yd <= kSpiritHealerQueueYd)
            return creature;
        if (!nearest || yd < nearestYd)
        {
            nearest = creature;
            nearestYd = yd;
        }
    }
    return nearest;
}

// The core's area spirit heal (Spell::EffectSpiritHeal, SpellEffects.cpp: the 22012 wave) in its own order. The host runs it
// for a bot the wave did not reach within the healer's own interval, so a bot never waits longer than a player would.
void CompleteSpiritHeal(Player* player)
{
    player->ResurrectPlayer(1);
    player->CastSpell(player, SPELL_PET_SUMMONED, true);
    player->CastSpell(player, SPELL_SPIRIT_HEAL_MANA, true);
    player->SpawnCorpseBones(false);
}

// D6: release at once, then wait at the nearest area spirit healer of the bot's own team. The core sets Waiting to Resurrect and
// revives in waves; the host completes a wave the core did not deliver after its own interval. The decisions are
// ai/playerbot/policy/bg/BgHealerPolicy.h.
void SpiritHealer(Player* player, Track& track, std::uint32_t now)
{
    Creature* healer = UsableHealer(player);
    ObjectGuid const queued = player->GetSpiritHealerGUID();
    BgHealerFacts facts;
    facts.healerFound = healer != nullptr;
    facts.healerFriendly = healer != nullptr;   // UsableHealer returns only the bot's own team
    facts.healerYd = healer ? player->GetDistance(healer) : 0;
    facts.queuedAtThisHealer = healer != nullptr && queued == healer->GetGUID();
    facts.waitedFullWave = track.ghostSinceMs && now - track.ghostSinceMs >= kSpiritHealerWaveMs;
    if (facts.queuedAtThisHealer)
    {
        if (!track.healerWaitSinceMs)
            track.healerWaitSinceMs = now;
        facts.queuedForMs = now - track.healerWaitSinceMs;
    }

    switch (BgHealerStepFor(facts))
    {
        case BgHealerStep::None:
            // A queue the core cannot revive from (the healer was replaced, despawned, or is of the other team) would stay set
            // forever and keep a newer healer's wave from matching; drop it so the next usable healer takes the request.
            if (!queued.IsEmpty())
            {
                player->SetAreaSpiritHealer(nullptr);
                track.healerWaitSinceMs = 0;
            }
            return;
        case BgHealerStep::Walk:
            if (!queued.IsEmpty())
            {
                // The wave covers 20 yd around the healer (spell 22012's radius): outside it a queue entry is a wait that can
                // never end, so the bot walks back in and asks again.
                player->SetAreaSpiritHealer(nullptr);
                track.healerWaitSinceMs = 0;
            }
            if (now < track.healerRetryMs)
                return;
            track.healerRetryMs = now + kSpiritHealerWalkRetryMs;
            player->GetMotionMaster()->MovePoint(0, healer->GetPosition(), true);
            return;
        case BgHealerStep::Queue:
            if (!queued.IsEmpty())
                player->SetAreaSpiritHealer(nullptr);
            if (WorldSession* session = player->GetSession())
            {
                WorldPackets::Battleground::AreaSpiritHealerQueue packet{ WorldPacket(CMSG_AREA_SPIRIT_HEALER_QUEUE) };
                packet.HealerGuid = healer->GetGUID();
                session->HandleAreaSpiritHealerQueueOpcode(packet);
                if (player->GetSpiritHealerGUID() == healer->GetGUID())
                {
                    track.healerWaitSinceMs = now;
                    LogEvent("healer", track, "queue", TeamWord(player->GetBGTeam()));
                    TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} queues at the area spirit healer {:.0f} yd away",
                        player->GetName(), facts.healerYd);
                }
                else
                    track.healerRetryMs = now + kSpiritHealerWalkRetryMs;
            }
            return;
        case BgHealerStep::Wait:
            return;
        case BgHealerStep::Revive:
            CompleteSpiritHeal(player);
            track.healerWaitSinceMs = 0;
            track.ghostSinceMs = 0;
            LogEvent("healer", track, "revive", TeamWord(player->GetBGTeam()));
            TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} revived by the spirit healer after {} s", player->GetName(),
                kSpiritHealerWaveMs / 1000);
            return;
        case BgHealerStep::ReviveHere:
            // No usable healer reached the bot within the wave's interval (none at its graveyard, one of the other team, or a
            // guide it cannot reach). It is revived where the core put it — the graveyard — rather than left dead for the match.
            CompleteSpiritHeal(player);
            track.healerWaitSinceMs = 0;
            track.ghostSinceMs = 0;
            LogEvent("healer", track, "no-healer", TeamWord(player->GetBGTeam()));
            TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} revived at its graveyard after {} s without a usable spirit healer",
                player->GetName(), kSpiritHealerWaveMs / 1000);
            return;
    }
}

// The human a bound bot follows: its bound master, or the group leader that queued its group while the engine has not bound it.
ObjectGuid HumanToFollow(ObjectGuid botGuid, Track const& track)
{
    ObjectGuid const master = BotMgr::Instance().MasterOf(botGuid);
    return master.IsEmpty() ? track.follower : master;
}

// The human has ENTERED the instance: the core adds a player to Battleground::GetPlayers() at the world-port ack, after
// SetBattlegroundId. An invitation (or a player still porting) is not enough (D4.1: the bot only enters with its human).
bool MasterEnteredInstance(ObjectGuid botGuid, Track const& track)
{
    ObjectGuid const human = HumanToFollow(botGuid, track);
    if (human.IsEmpty())
        return false;
    Player* master = ObjectAccessor::FindConnectedPlayer(human);
    if (!master || master->GetBattlegroundId() != track.instance)
        return false;
    Battleground* battleground = master->GetBattleground();
    return battleground && battleground->GetPlayers().count(human) != 0;
}

// A human's own battleground as (list, instance): what BgHumanInTrackMatch compares with the bot's track. (0, 0) when he is in
// none, so an arena or a missing battleground holds no queue.
std::pair<std::uint32_t, std::uint32_t> HumanBattleground(Player* human)
{
    Battleground* battleground = human ? human->GetBattleground() : nullptr;
    if (!battleground || !battleground->isBattleground())
        return { 0, 0 };
    return { MatchListId(battleground), battleground->GetInstanceID() };
}

// D5: a bound bot's queue entry stays only while its human is connected and still holds the same queue, or has entered THE match
// the bot queued for. A human who leaves the queue, cancels, logs out or ungroups leaves nothing for the core to take the bot
// out with; a human who went into another battleground left this queue too.
bool FollowerHoldsQueue(ObjectGuid botGuid, Track const& track)
{
    ObjectGuid const human = HumanToFollow(botGuid, track);
    Player* master = human.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(human);
    bool inQueue = false;
    if (master && !master->InBattleground() && master->InBattlegroundQueue())
    {
        BattlegroundQueueTypeId const queueId = QueueIdOf(track.listId);
        if (master->GetBattlegroundQueueIndex(queueId) < PLAYER_MAX_BATTLEGROUND_QUEUES)
        {
            BgMapInfo const* map = BgMapByList(track.listId);
            PVPDifficultyEntry const* own = map && map->mapId
                ? DB2Manager::GetBattlegroundBracketByLevel(map->mapId, master->GetLevel()) : nullptr;
            inQueue = own && std::uint32_t(own->GetBracketId()) == track.bracket;
        }
    }
    auto const [humanList, humanInstance] = HumanBattleground(master);
    bool const inTrackMatch = BgHumanInTrackMatch(humanList, humanInstance, track.listId, track.instance);
    return BgBoundQueueHeld(!human.IsEmpty(), master != nullptr, inQueue, inTrackMatch);
}

// Does the instance already hold a human, inside it or already porting into it? A free bot declines an invite into an instance
// whose only players would be bots. The human who accepted can be in the second between his accept and his world-port ack, when
// Battleground::GetPlayers() does not list him yet but his GetBattlegroundId() already names the instance.
bool HumanInInstance(std::uint32_t listId, std::uint32_t instance)
{
    if (!instance)
        return false;
    for (auto const& [accountId, session] : sWorld->GetAllSessions())
    {
        if (!session || session->IsBot())
            continue;
        Player* player = session->GetPlayer();
        if (!player || !player->InBattleground())
            continue;
        Battleground* battleground = player->GetBattleground();
        if (battleground && battleground->GetInstanceID() == instance && MatchListId(battleground) == listId)
            return true;
    }
    return false;
}

// The refusals that still matter at the moment an invitation comes due. The invitation only enters an instance that already
// exists, so only Bg.MaxBots still applies here, never the instance cap. A bound bot's human is the invitation rule's own
// business (BgHumanEntryInviteAnswer); a run or a match it is already in declines either way.
bool AcceptUsable(Player* player, Track& track)
{
    BgMapInfo const* map = BgMapByList(track.listId);
    PVPDifficultyEntry const* bracket = BracketOf(map, player);
    BgQueueCaps const caps = CapsOfCurrentWorld();
    BgQueueFacts facts;
    FillFacts(player, map, bracket, caps, facts);
    facts.inQueue = false;                       // it is queued: that is how the invitation found it
    if (BgAcceptCapsOver(caps))
        return false;
    if (BotMgr::Instance().IsFreeBot(player->GetGUID()))
        return BgAcceptEligible(facts);
    return !facts.inRun && !facts.inBattleground;
}

void TickInside(Player* player, Track& track, std::uint32_t now)
{
    Battleground* battleground = player->GetBattleground();
    if (!battleground || !battleground->isBattleground())
        return;                                      // an arena is not this round's business
    std::int32_t const status = std::int32_t(battleground->GetStatus());
    std::string const name = player->GetName();

    if (!track.inside)
    {
        track.inside = true;
        track.instance = battleground->GetInstanceID();
        track.listId = MatchListId(battleground);
        track.insideSinceMs = now;
        track.invited = false;
        track.inviteDueMs = 0;
        track.inviteDeadlineMs = 0;
        track.invitedAtMs = 0;
        track.leaveDueMs = 0;
        track.leaving = false;
        track.released = false;
        track.healerWaitSinceMs = 0;
        track.ghostSinceMs = 0;
        track.masterAbsentSinceMs = 0;
        track.havePos = false;
        track.name = name;
        LogEventImpl("join", track, "", TeamWord(player->GetBGTeam()), track.instance);
    }

    // D6: a dead bot in a battleground does not corpse-run (W1 is off here): it releases at once and waits at the spirit healer.
    if (!player->IsAlive())
    {
        if (!player->HasPlayerFlag(PLAYER_FLAGS_GHOST))
        {
            if (!track.released)
            {
                if (WorldSession* session = player->GetSession())
                {
                    WorldPackets::Misc::RepopRequest packet{ WorldPacket(CMSG_REPOP_REQUEST) };
                    session->HandleRepopRequest(packet);
                    // The handler returns silently while the bot is being teleported or a prevent-resurrection aura is up; only
                    // the ghost flag says the release took, and anything else is retried next second.
                    track.released = player->HasPlayerFlag(PLAYER_FLAGS_GHOST);
                }
            }
        }
        else
        {
            // The full-wave clock starts once the core's repop teleport has settled, so a bot still porting into the graveyard
            // is not counted as waiting there.
            if (!player->IsBeingTeleported() && !track.ghostSinceMs)
                track.ghostSinceMs = now;
            SpiritHealer(player, track, now);
        }
    }
    else
    {
        track.released = false;
        track.healerWaitSinceMs = 0;
        track.ghostSinceMs = 0;
    }

    // The battleground objective rounds, after the death handling and before the leave decision. Before the start the bots wait
    // at their start location, in progress they take their step; each policy answers None for a bound bot, each round is inert
    // outside its own map, and Alterac Valley alone has its own switch (on unless an admin sets Bg.Av.Tactics = 0).
    if (!track.leaving && player->IsAlive() && (status == STATUS_WAIT_JOIN || status == STATUS_IN_PROGRESS))
    {
        TickAvTactics(player, now);
        TickWsgTactics(player, now);
        TickAbTactics(player, now);
    }

    if (!track.havePos)
    {
        track.x = player->GetPositionX();
        track.y = player->GetPositionY();
        track.z = player->GetPositionZ();
        track.havePos = true;
        track.lastMoveMs = now;
    }
    else
    {
        float const dx = player->GetPositionX() - track.x;
        float const dy = player->GetPositionY() - track.y;
        float const dz = player->GetPositionZ() - track.z;
        if (dx * dx + dy * dy + dz * dz > kMoveSampleYd * kMoveSampleYd)
        {
            track.x = player->GetPositionX();
            track.y = player->GetPositionY();
            track.z = player->GetPositionZ();
            track.lastMoveMs = now;
        }
    }

    if (status == STATUS_WAIT_LEAVE && !track.leaveDueMs)
        track.leaveDueMs = now + BgMatchOverLeaveDelayMs(rand32());
    bool const matchOverDone = track.leaveDueMs && now >= track.leaveDueMs;
    bool const free = BotMgr::Instance().IsFreeBot(player->GetGUID());
    if (!free)
    {
        // A bound bot's own leave comes from the core when its human leaves; when the human never entered (a lapsed invite, a
        // logout, a cancel after the bot accepted) nothing would ever take it out of a match it sits in alone.
        bool const masterHere = MasterEnteredInstance(player->GetGUID(), track);
        if (masterHere)
            track.masterAbsentSinceMs = 0;
        else if (!track.masterAbsentSinceMs)
            track.masterAbsentSinceMs = now ? now : 1;
        std::uint32_t const away = track.masterAbsentSinceMs ? now - track.masterAbsentSinceMs : 0;
        if (!track.leaving && BgMasterLeave(false, masterHere, away))
        {
            player->LeaveBattleground(true, /*withoutDeserterDebuff*/ true);
            LogEvent("leave", track, "master-gone", TeamWord(player->GetBGTeam()));
            track.leaving = true;
        }
        return;
    }
    BgLeaveAction const action = BgLeaveDecision(free, status, matchOverDone, now - track.insideSinceMs,
        S().maxMinutes * 60000u);
    if (!track.leaving && action != BgLeaveAction::Stay)
    {
        if (action == BgLeaveAction::LeaveMatchOver)
        {
            player->LeaveBattleground();                 // the core casts no Deserter in STATUS_WAIT_LEAVE
            LogEvent("leave", track, "match-over", TeamWord(player->GetBGTeam()));
        }
        else
        {
            player->LeaveBattleground(true, /*withoutDeserterDebuff*/ true);
            LogEvent("leave", track, "max-minutes", TeamWord(player->GetBGTeam()));
        }
        track.leaving = true;
    }
}

void TickQueued(Player* player, Track& track, std::uint32_t now, bool humanWaiting)
{
    ObjectGuid const botGuid = player->GetGUID();
    bool const free = BotMgr::Instance().IsFreeBot(botGuid);
    BgMapInfo const* map = BgMapByList(track.listId);
    PVPDifficultyEntry const* bracket = BracketOf(map, player);
    BattlegroundQueueTypeId const queueId = QueueIdOf(track.listId);

    // The map stopped being played under this bot (a config reload dropped it, or `random` lost a map it needs): no invitation
    // is answered and no queue slot is kept.
    if (!PlayedMap(track.listId))
    {
        if (track.invited)
            SendPort(player, track.listId, false);
        RemoveFromQueue(player, track);
        LogEvent("leave", track, "map-off", TeamWord(player->GetTeam()));
        TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} leaves the {} queue (its map is no longer played)", player->GetName(),
            BgMapName(track.listId));
        return;
    }

    // D5: a bot its human's group queued follows that human, also out of the queue: the core's own leave runs only on the
    // human's CMSG_BATTLEFIELD_LEAVE inside a match, so a cancel, a logout or an ungroup would otherwise leave the bot queued
    // with no human and no end. An unbound bot (its master changed or went away) has been let go and leaves too.
    if (!track.weQueued)
    {
        ObjectGuid const masterNow = BotMgr::Instance().MasterOf(botGuid);
        bool const unbound = !track.masterAtQueue.IsEmpty() && masterNow != track.masterAtQueue;
        bool const followsHuman = unbound || !free;
        if ((unbound || (followsHuman && !FollowerHoldsQueue(botGuid, track))))
        {
            RemoveFromQueue(player, track);
            LogEvent("leave", track, "master-gone", TeamWord(player->GetTeam()));
            TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} leaves the {} queue (its human is gone)", player->GetName(),
                BgMapName(track.listId));
            return;
        }
    }

    if (track.invited)
    {
        if (!player->InBattlegroundQueueForBattlegroundQueueType(queueId))
            return;                                  // the core removed the entry: the next pass erases the track
        bool const usable = AcceptUsable(player, track);
        bool const acceptDue = now >= track.inviteDueMs;
        bool const deadlinePassed = BgInviteDeadlinePassed(now, track.inviteDeadlineMs);
        bool const humanInside = free ? HumanInInstance(track.listId, track.instance)
                                      : MasterEnteredInstance(botGuid, track);
        BgInviteReply const answer =
            BgHumanEntryInviteAnswer(usable, humanInside, acceptDue, deadlinePassed, track.autonomous && S().autonomous && free);
        if (answer == BgInviteReply::Wait)
            return;
        bool const accept = answer == BgInviteReply::Accept;
        track.invited = false;
        track.inviteDueMs = 0;
        track.inviteDeadlineMs = 0;
        track.invitedAtMs = 0;
        if (!SendPort(player, track.listId, accept))
        {
            track.leaving = true;                    // the queue slot is gone: nothing to answer
            LogEvent("leave", track, "no-slot");
            return;
        }
        if (!accept)
        {
            track.leaving = true;                    // the decline takes the queue entry with it
            LogEvent("leave", track, "declined");
            TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} declined its invitation ({})", player->GetName(),
                free ? "no human in the instance" : "its human did not enter");
        }
        else
            TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} accepted its invitation (map {})", player->GetName(),
                BgMapName(track.listId));
        return;
    }

    if (!track.weQueued)
        return;                                     // a human's group put it here and the human still holds it
    BgQueueCaps const caps{};
    BgQueueFacts facts;
    FillFacts(player, map, bracket, caps, facts);
    if (BgMustLeaveQueue(facts))
    {
        char const* why = !facts.free ? "bound" : (facts.inRun ? "run" : "left-pool");
        RemoveFromQueue(player, track);
        LogEvent("leave", track, why, TeamWord(player->GetTeam()));
        TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} leaves the {} queue ({})", player->GetName(),
            BgMapName(track.listId), why);
        return;
    }
    // A module bot waits only while its bucket still has a human, and not forever either way: a queue entry with no human left
    // could otherwise be matched into a bot-only instance, and a human's own cancel would leave the pool holding its session.
    if (humanWaiting)
        track.orphanSinceMs = 0;
    else if (!track.orphanSinceMs)
        track.orphanSinceMs = now ? now : 1;
    std::uint32_t const orphanMs = track.orphanSinceMs ? now - track.orphanSinceMs : 0;
    std::uint32_t const queuedMs = track.queuedAtMs ? now - track.queuedAtMs : 0;
    BgQueueDrop const drop = BgQueuedDrop(humanWaiting, orphanMs, queuedMs);
    if (drop == BgQueueDrop::None)
        return;
    RemoveFromQueue(player, track);
    LogEvent("leave", track, BgQueueDropWhy(drop), TeamWord(player->GetTeam()));
    TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} leaves the {} queue ({})", player->GetName(),
        BgMapName(track.listId), BgQueueDropWhy(drop));
}

// Every (list, bracket) bucket a non-bot session is queued (or invited) in: one scan per second for the whole tracked queue.
struct BucketKey
{
    std::uint32_t listId = 0;
    std::uint32_t bracket = 0;

    bool operator<(BucketKey const& other) const
    {
        return listId != other.listId ? listId < other.listId : bracket < other.bracket;
    }
};

std::set<BucketKey> HumanBuckets()
{
    std::set<BucketKey> buckets;
    for (auto const& [accountId, session] : sWorld->GetAllSessions())
    {
        if (!session || session->IsBot())
            continue;
        Player* player = session->GetPlayer();
        if (!player || !player->IsInWorld() || player->InBattleground() || !player->InBattlegroundQueue())
            continue;
        for (std::uint8_t i = 0; i < PLAYER_MAX_BATTLEGROUND_QUEUES; ++i)
        {
            BattlegroundQueueTypeId const queueId = player->GetBattlegroundQueueTypeId(i);
            if (queueId == BATTLEGROUND_QUEUE_NONE)
                continue;
            BgMapInfo const* map = BgMapByList(queueId.BattlemasterListId);
            if (!map || !map->mapId)
                continue;
            PVPDifficultyEntry const* own = DB2Manager::GetBattlegroundBracketByLevel(map->mapId, player->GetLevel());
            if (!own)
                continue;
            buckets.insert(BucketKey{ map->listId, std::uint32_t(own->GetBracketId()) });
        }
    }
    return buckets;
}

// A bound bot its human's group queued is normally tracked by OnBattlegroundQueueJoin; this picks up the ones that joined while
// the module was not looking (a reload, a group join before the module was enabled), so no bound queue entry can outlive its
// human untracked.
void TrackQueuedBots()
{
    State& s = S();
    std::uint32_t const now = NowMs();
    for (ObjectGuid const guid : BotMgr::Instance().BotGuids())
    {
        auto const found = s.bots.find(guid.GetCounter());
        if (found != s.bots.end() && (found->second.inside || found->second.invited || found->second.weQueued))
            continue;
        Player* player = BotMgr::Instance().FindBot(guid);
        if (!player || !player->InBattlegroundQueue())
            continue;
        ObjectGuid const master = BotMgr::Instance().MasterOf(guid);
        if (master.IsEmpty())
            continue;                                   // not bound: only a human's group entry is followed here
        for (std::uint8_t i = 0; i < PLAYER_MAX_BATTLEGROUND_QUEUES; ++i)
        {
            BattlegroundQueueTypeId const queueId = player->GetBattlegroundQueueTypeId(i);
            if (queueId == BATTLEGROUND_QUEUE_NONE)
                continue;
            BgMapInfo const* map = PlayedMap(queueId.BattlemasterListId);
            if (!map || !map->mapId)
                continue;
            PVPDifficultyEntry const* own = DB2Manager::GetBattlegroundBracketByLevel(map->mapId, player->GetLevel());
            if (!own)
                continue;
            Track& track = s.bots[guid.GetCounter()];
            track.name = player->GetName();
            track.listId = map->listId;
            track.bracket = std::uint32_t(own->GetBracketId());
            track.weQueued = false;
            track.ours = false;
            track.autonomous = false;
            track.instance = 0;
            track.follower = master;
            track.masterAtQueue = master;
            track.queuedAtMs = now;
            track.invited = false;
            track.inviteDeadlineMs = 0;
            track.invitedAtMs = 0;
            track.inside = false;
            track.leaving = false;
            track.orphanSinceMs = 0;
            break;
        }
    }
}

void TickBots(std::uint32_t now)
{
    State& s = S();
    TrackQueuedBots();
    std::set<BucketKey> humanBuckets;            // computed once, only when a bot is actually waiting in a queue
    bool haveBuckets = false;
    for (auto itr = s.bots.begin(); itr != s.bots.end();)
    {
        ObjectGuid const guid = PlayerGuidOf(itr->first);
        Track& track = itr->second;
        Player* player = BotMgr::Instance().FindBot(guid);
        if (!player)
        {
            // A logged-in bot mid-teleport has no Player in the world for a tick; its track must survive it. Only a bot that is
            // no longer a bot at all has logged out.
            if (BotMgr::Instance().IsBot(guid))
            {
                ++itr;
                continue;
            }
            if (!track.leaving)
                LogEvent("leave", track, "logout");
            itr = s.bots.erase(itr);
            continue;
        }
        if (player->InBattleground())
        {
            TickInside(player, track, now);
            ++itr;
            continue;
        }
        if (player->InBattlegroundQueue() &&
            player->InBattlegroundQueueForBattlegroundQueueType(QueueIdOf(track.listId)))
        {
            if (!haveBuckets)
            {
                humanBuckets = HumanBuckets();
                haveBuckets = true;
            }
            // A seeded entry still waiting for its invitation gives the slot back as soon as a real player queues anywhere: the
            // seeder has already stopped for the human fill, and the entry would otherwise reserve an instance for the queue
            // timeout. An invited or inside bot stays: the match already counts its slot.
            if (BgSeededQueueYields(track.autonomous, s.autonomous, track.invited, track.inside, !humanBuckets.empty()))
            {
                RemoveFromQueue(player, track);
                LogEvent("leave", track, "human-waiting", TeamWord(player->GetTeam()));
                TC_LOG_INFO("tortoisebots", "TortoiseBots bg: {} gives up its {} bot-only queue entry (a human is waiting)",
                    player->GetName(), BgMapName(track.listId));
                ++itr;
                continue;
            }
            // A bot the autonomous seeder queued waits for a bot-only match, not for a human's bucket: its seeded bracket is its
            // demand, so the orphan rule must not take it out after the humanless grace.
            TickQueued(player, track, now,
                humanBuckets.count(BucketKey{ track.listId, track.bracket }) != 0 || (track.autonomous && s.autonomous));
            ++itr;
            continue;
        }
        if (!track.leaving)
            LogEvent("leave", track, track.inside ? "out" : "queue-end");
        itr = s.bots.erase(itr);
    }
}

struct Demand
{
    std::uint32_t listId = 0;
    std::uint32_t bracket = 0;
    std::vector<ObjectGuid> humans;
};

// What one (list, bracket) bucket holds right now: the core's uninvited queue, the invitations still in flight (humans and the
// module's bots), the target and the deficit window. The fill, the orphan rule and the creation veto all read this one view, so
// "waiting" means the same thing in all three.
BgBucketFacts BucketFacts(std::uint32_t listId, std::uint32_t bracket, std::uint32_t now)
{
    BgBucketFacts facts;
    BgMapInfo const* map = BgMapByList(listId);
    BattlegroundTemplate const* templ = sBattlegroundMgr->GetBattlegroundTemplateByTypeId(BattlegroundTypeId(listId));
    if (!map || !map->mapId || !templ)
        return facts;
    std::uint32_t maxPerTeam = templ->GetMaxPlayersPerTeam();
    std::uint32_t minPerTeam = 0;
    if (map->kind == BgMapKind::Random)
    {
        // A random match can land on any map the core's list can pick, so both sides must reach every pick's own minimum, and no
        // pick may be asked for more than its full side. The bracket map itself (template 32's first map) is not the pick.
        std::vector<BgRandomMapLimits> limits;
        limits.reserve(map->randomMaps.size());
        maxPerTeam = 0;
        for (std::uint32_t mapId : map->randomMaps)
        {
            BgMapInfo const* pickedMap = BgMapByMapId(mapId);
            BattlegroundTemplate const* picked = pickedMap
                ? sBattlegroundMgr->GetBattlegroundTemplateByTypeId(BattlegroundTypeId(pickedMap->listId)) : nullptr;
            if (!picked || !pickedMap || picked->MapIDs.empty() || std::uint32_t(picked->MapIDs.front()) != mapId)
                continue;
            std::uint32_t const pickedMax = picked->GetMaxPlayersPerTeam();
            std::uint32_t const pickedMin = BgSideMin(pickedMap->kind == BgMapKind::Av ? S().avMinPerTeam : S().minPerTeam,
                picked->GetMinPlayersPerTeam(), pickedMax);
            limits.push_back(BgRandomMapLimits{ pickedMin, pickedMax });
            maxPerTeam = maxPerTeam ? std::min(maxPerTeam, pickedMax) : pickedMax;
        }
        minPerTeam = BgRandomSideMin(limits);
    }
    else
    {
        // The module's own minimum, but never below the core's match minimum for this map (Alterac Valley's row asks for 10 a side;
        // ignoring it filled a 5-bot side the core then refused to start).
        std::uint32_t const moduleMin = map->kind == BgMapKind::Av ? S().avMinPerTeam : S().minPerTeam;
        minPerTeam = BgSideMin(moduleMin, templ->GetMinPlayersPerTeam(), maxPerTeam);
    }
    facts.target = HumanBgSideTarget(minPerTeam, maxPerTeam);
    facts.autonomous = S().autonomous;
    BattlegroundQueueTypeId const queueId =
        BattlegroundMgr::BGQueueTypeId(uint16(listId), BattlegroundQueueIdType::Battleground, false, 0);
    BattlegroundQueue& queue = sBattlegroundMgr->GetBattlegroundQueue(queueId);
    for (std::uint32_t side = 0; side < 2; ++side)
        facts.waiting[side] = queue.GetQueuedPlayersCount(TeamId(SideTeam(side)), BattlegroundBracketId(bracket));

    // GetQueuedPlayersCount skips invited groups, so the invitations in flight are added by hand: a second batch queued while a
    // human's invite is pending would push the sides past the target.
    for (auto const& [accountId, session] : sWorld->GetAllSessions())
    {
        if (!session || session->IsBot())
            continue;
        Player* player = session->GetPlayer();
        if (!player || !player->IsInWorld() || player->InBattleground())
            continue;
        if (player->GetBattlegroundQueueIndex(queueId) >= PLAYER_MAX_BATTLEGROUND_QUEUES)
            continue;
        PVPDifficultyEntry const* own = DB2Manager::GetBattlegroundBracketByLevel(map->mapId, player->GetLevel());
        if (!own || std::uint32_t(own->GetBracketId()) != bracket)
            continue;
        facts.humanWaiting = true;
        GroupQueueInfo info{};
        if (queue.GetPlayerGroupInfoData(player->GetGUID(), &info) && info.IsInvitedToBGInstanceGUID)
            ++facts.invited[TeamIndex(info.Team)];
    }
    for (auto const& [guid, track] : S().bots)
    {
        if (track.inside || track.listId != listId || track.bracket != bracket)
            continue;
        facts.moduleBots = true;
        if (track.ours)
            ++facts.heldBots;
        if (!track.invited)
        {
            // Only the fill's own waiting bots are a reservation a release can take back, and never a leftover of a match the
            // human is already inside: that one waits for the core's free-slot fill.
            if (track.ours && track.weQueued && !DemandInInstance(track.serves, listId))
                if (Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid)))
                    ++facts.queuedBots[TeamIndex(player->GetTeam())];
            continue;
        }
        Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        if (!player)
            continue;
        ++facts.invited[TeamIndex(player->GetTeam())];
    }

    for (std::uint32_t side = 0; side < 2; ++side)
    {
        auto itr = S().deficits.find(DeficitKey(listId, bracket, side));
        if (itr != S().deficits.end() && itr->second.sinceMs && now - itr->second.sinceMs >= kBgDeficitMs)
            facts.deficitDone = true;
    }
    return facts;
}

// Seed entries queued for this bucket may open a new bot-only match only while the seeder's own instance budget has room for one
// more: a budget lowered after the entries were queued, or two buckets queued under a bigger one, must not start a second
// bot-only match past Bg.AutonomousMaxInstances. Running bot-only matches are counted by their instance; another bucket still
// waiting is one more match, unless that bucket already has a running match (its entries are top-ups, not a new instance).
bool SeedCreateAllowed(std::uint32_t listId, std::uint8_t bracketId)
{
    State& s = S();
    bool seedQueued = false;
    std::set<std::uint32_t> instances;
    std::set<std::pair<std::uint32_t, std::uint32_t>> running;
    std::set<std::pair<std::uint32_t, std::uint32_t>> queued;
    for (auto const& [guid, track] : s.bots)
    {
        if (!track.autonomous || !track.ours)
            continue;
        if (track.instance)
        {
            instances.insert(track.instance);
            running.emplace(track.listId, track.bracket);
            continue;
        }
        if (track.invited)
            continue;
        if (track.listId == listId && track.bracket == bracketId)
        {
            seedQueued = true;
            continue;
        }
        queued.emplace(track.listId, track.bracket);
    }
    if (!seedQueued)
        return true;
    // Queued buckets after this one are not committed yet: if the budget is short, the lower (list, bracket) wins, so one of
    // them still starts instead of all of them being held back.
    std::pair<std::uint32_t, std::uint32_t> const self{ listId, bracketId };
    std::uint32_t queuedMatches = 0;
    for (auto const& bucket : queued)
        if (!running.count(bucket) && bucket < self)
            ++queuedMatches;
    return BgSeedMayOpen(std::uint32_t(instances.size()), queuedMatches, s.autonomousMaxInstances);
}

// True when the core may not create an instance for this list and bracket yet (WorldScript::CanCreateBattleground). A 1v1 made
// from a batch of bots is exactly what this stops: the queue starts once both sides reach the target, or once the pool has proven
// it cannot fill them for the deficit window.
bool CanCreate(std::uint32_t listId, std::uint8_t bracketId)
{
    State& s = S();
    if (!s.configured)
        LoadConfig();
    if (!s.enabled)
        return true;
    // A map this round does not play (config Bg.Maps, arena, random) is never held back: the module has no bots for it.
    if (!PlayedMap(listId))
        return true;
    // A queued seed opens a new bot-only match only within the seeder's own instance budget.
    if (s.autonomous && s.autonomousMaxInstances && !SeedCreateAllowed(listId, bracketId))
    {
        TC_LOG_DEBUG("tortoisebots", "TortoiseBots bg: holding {} bracket {} back from another bot-only match", BgMapName(listId),
            uint32(bracketId));
        return false;
    }
    // A cap of 0 turns the fill off on purpose: holding humans for bots that may never be queued is not this hook's business.
    if (!s.fillHumanQueues || !s.maxBots || !s.maxInstances)
        return true;
    bool const veto = BgVetoCreate(BucketFacts(listId, bracketId, NowMs()));
    if (veto)
        TC_LOG_DEBUG("tortoisebots", "TortoiseBots bg: holding {} bracket {} back until the queue reaches its target", BgMapName(listId),
            uint32(bracketId));
    return !veto;
}

// The core re-evaluates a queue on a join, a decline, a leave and an invite timeout, never on an accept: without this the bots
// still waiting after the human entered would never be pulled into his instance. Every bucket with a human demand or with a
// module-queued, uninvited bot is re-evaluated each pass.
void ScheduleQueues(std::vector<Demand> const& demands)
{
    std::set<BucketKey> buckets;
    for (Demand const& demand : demands)
        buckets.insert(BucketKey{ demand.listId, demand.bracket });
    for (auto const& [guid, track] : S().bots)
        if (!track.inside && !track.invited)
            buckets.insert(BucketKey{ track.listId, track.bracket });
    for (BucketKey const& bucket : buckets)
        sBattlegroundMgr->ScheduleQueueUpdate(0,
            BattlegroundMgr::BGQueueTypeId(uint16(bucket.listId), BattlegroundQueueIdType::Battleground, false, 0),
            BattlegroundBracketId(bucket.bracket));
}

// Bots a side can still be filled from in this bracket, under the pass's caps (a dry run of the candidate checks). `ungroupedOnly`
// is the autonomous seeder's rule: a group leader would pull its members into a bot-only match they never queued for.
std::uint32_t AvailableBots(std::vector<ObjectGuid> const& guids, BgMapInfo const* map, PVPDifficultyEntry const* demandBracket,
                            BgQueueCaps const& caps, std::uint32_t side, bool ungroupedOnly = false)
{
    std::uint32_t available = 0;
    for (ObjectGuid const guid : guids)
    {
        Player* player = BotMgr::Instance().FindBot(guid);
        if (!player || TeamIndex(player->GetTeam()) != side)
            continue;
        if (ungroupedOnly && player->GetGroup())
            continue;
        BgQueueFacts facts;
        FillFacts(player, map, demandBracket, caps, facts);
        if (BgQueueRefusalOf(facts) == BgRefusal::None)
            ++available;
    }
    return available;
}

bool GroupHasHuman(Group const* group)
{
    if (!group)
        return false;
    for (GroupReference const& reference : group->GetMembers())
    {
        Player const* member = reference.GetSource();
        if (member && !BotMgr::Instance().IsBot(member->GetGUID()))
            return true;
    }
    return false;
}

// Inside a battleground, Player::GetGroup() points to the match's raid group (which includes all humans on that side), so only
// GetOriginalGroup() — or a non-BG party — represents the player's own pre-match group.
bool BotGroupedWithHuman(Player const* bot, Battleground const* battleground, Track const* track)
{
    if (track && !track->follower.IsEmpty())
        return true;
    if (!bot)
        return false;
    if (GroupHasHuman(bot->GetOriginalGroup()))
        return true;
    Group const* current = bot->GetGroup();
    Group const* bgRaid = battleground ? battleground->GetBgRaid(bot->GetBGTeam()) : nullptr;
    if (current && current != bgRaid && GroupHasHuman(current))
        return true;
    return false;
}

bool BotCarriesWsgFlag(Player const* bot)
{
    return bot && (bot->HasAura(kWsgCarrierAuraWarsong) || bot->HasAura(kWsgCarrierAuraSilverwing));
}

void FillCandidateScore(Battleground const* battleground, Player* bot, BgRoomCandidate& candidate)
{
    if (!battleground || !bot)
        return;
    BattlegroundScore const* score = battleground->GetBattlegroundScore(bot);
    if (!score)
        return;
    candidate.honorableKills = score->GetHonorableKills();
    std::uint32_t objectives = 0;
    for (std::uint8_t i = 0; i < 5; ++i)
        objectives += score->GetAttr(i);
    candidate.objectives = objectives;
}

// When a real player (or human-led group) waits uninvited in a battleground queue and an existing instance of that
// map/bracket has no physical room for them on their faction while free module bots occupy seats there, remove the lowest-score,
// most recently joined eligible bot(s) without Deserter and schedule the core's queue update so the human takes their place.
// Why a waiting human got no seat this pass (no instance seen, no instance to pick, too few eligible bots, waiting for a busy
// bot): one line per human and reason, written again only when the reason changes, so a live check can read why no bot left.
void NoteMakeRoomSkip(ObjectGuid human, std::string const& reason)
{
    static std::map<ObjectGuid, std::string> last;
    auto& slot = last[human];
    if (slot == reason)
        return;
    slot = reason;
    TC_LOG_INFO("tortoisebots", "TortoiseBots bg: make-room skip human={} {}", human.ToString(), reason);
}

void MakeRoomForPlayers(std::uint32_t /*now*/)
{
    State& s = S();
    s.madeRoom.clear();
    s.makeRoomRetry = false;
    if (!s.makeRoomForPlayers)
        return;

    struct HumanQueueGroup
    {
        std::uint32_t listId = 0;
        std::uint32_t bracket = 0;
        Team team = ALLIANCE;
        std::uint32_t need = 0;
        std::uint32_t joinTime = 0;
        ObjectGuid keyGuid;
    };

    std::vector<HumanQueueGroup> groups;
    std::set<std::pair<std::pair<std::uint32_t, std::uint32_t>, ObjectGuid>> seen;
    std::set<std::pair<std::uint32_t, std::uint32_t>> demandBuckets;
    for (auto const& [accountId, session] : sWorld->GetAllSessions())
    {
        if (!session || session->IsBot())
            continue;
        Player* player = session->GetPlayer();
        if (!player || !player->IsInWorld() || player->InBattleground() || !player->InBattlegroundQueue())
            continue;
        for (std::uint8_t i = 0; i < PLAYER_MAX_BATTLEGROUND_QUEUES; ++i)
        {
            BattlegroundQueueTypeId const queueId = player->GetBattlegroundQueueTypeId(i);
            if (queueId == BATTLEGROUND_QUEUE_NONE)
                continue;
            BgMapInfo const* map = PlayedMap(queueId.BattlemasterListId);
            if (!map)
                continue;
            BattlegroundTemplate const* templ =
                sBattlegroundMgr->GetBattlegroundTemplateByTypeId(BattlegroundTypeId(map->listId));
            if (!templ || templ->MapIDs.empty())
                continue;
            PVPDifficultyEntry const* bracket = DB2Manager::GetBattlegroundBracketByLevel(templ->MapIDs.front(), player->GetLevel());
            if (!bracket)
            {
                NoteMakeRoomSkip(player->GetGUID(), "reason=no-bracket level=" + std::to_string(player->GetLevel()));
                continue;
            }
            GroupQueueInfo info{};
            if (!sBattlegroundMgr->GetBattlegroundQueue(queueId).GetPlayerGroupInfoData(player->GetGUID(), &info))
            {
                NoteMakeRoomSkip(player->GetGUID(), "reason=no-queue-info");
                continue;
            }
            if (info.IsInvitedToBGInstanceGUID)
                continue;
            ObjectGuid const keyGuid = info.Players.empty() ? player->GetGUID() : info.Players.begin()->first;
            std::uint32_t const bracketId = std::uint32_t(bracket->GetBracketId());
            if (!seen.emplace(std::make_pair(map->listId, bracketId), keyGuid).second)
                continue;
            HumanQueueGroup entry;
            entry.listId = map->listId;
            entry.bracket = bracketId;
            entry.team = info.Team;
            entry.need = std::uint32_t(info.Players.empty() ? 1 : info.Players.size());
            entry.joinTime = info.JoinTime;
            entry.keyGuid = keyGuid;
            groups.push_back(entry);
            demandBuckets.emplace(map->listId, bracketId);
        }
    }
    if (groups.empty())
        return;

    std::sort(groups.begin(), groups.end(), [](HumanQueueGroup const& a, HumanQueueGroup const& b)
    {
        if (a.joinTime != b.joinTime)
            return a.joinTime < b.joinTime;
        return a.keyGuid < b.keyGuid;
    });

    // Collect every running/waiting instance per demanded (listId, bracket), including full ones the core removed from its
    // free-slot queue.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::set<std::uint32_t>> instancesByBucket;
    auto recordInstance = [&](Battleground const* bg)
    {
        if (!bg || !bg->isBattleground())
            return;
        if (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS)
            return;
        std::pair<std::uint32_t, std::uint32_t> const bucket{ MatchListId(bg), std::uint32_t(bg->GetBracketId()) };
        if (demandBuckets.count(bucket))
            instancesByBucket[bucket].insert(bg->GetInstanceID());
    };
    for (auto const& [guid, track] : s.bots)
    {
        if (!track.instance)
            continue;
        std::pair<std::uint32_t, std::uint32_t> const bucket{ track.listId, track.bracket };
        if (demandBuckets.count(bucket))
            instancesByBucket[bucket].insert(track.instance);
    }
    for (ObjectGuid const guid : BotMgr::Instance().BotGuids())
        if (Player* bot = BotMgr::Instance().FindBot(guid); bot && bot->InBattleground())
            recordInstance(bot->GetBattleground());
    for (auto const& [accountId, session] : sWorld->GetAllSessions())
        if (session && !session->IsBot() && session->GetPlayer() && session->GetPlayer()->InBattleground())
            recordInstance(session->GetPlayer()->GetBattleground());

    std::map<std::uint32_t, std::uint32_t[2]> reservedSeats;
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> bucketHasUnaccommodated;
    std::set<std::pair<std::uint32_t, std::uint32_t>> bucketsToSchedule;

    for (HumanQueueGroup const& entry : groups)
    {
        std::pair<std::uint32_t, std::uint32_t> const bucket{ entry.listId, entry.bracket };
        auto instItr = instancesByBucket.find(bucket);
        if (instItr == instancesByBucket.end() || instItr->second.empty())
        {
            NoteMakeRoomSkip(entry.keyGuid, "reason=no-instance list=" + std::to_string(entry.listId) + " bracket=" +
                std::to_string(entry.bracket) + " instances_seen=" + std::to_string(instancesByBucket.size()));
            bucketHasUnaccommodated[bucket] = true;
            continue;
        }

        BattlegroundQueueTypeId const queueId = QueueIdOf(entry.listId);
        BattlegroundQueue& queue = sBattlegroundMgr->GetBattlegroundQueue(queueId);
        std::uint32_t const side = TeamIndex(entry.team);

        std::vector<BgInstanceRoomOption> options;
        std::map<std::uint32_t, std::vector<BgRoomCandidate>> candidatesByInstance;
        std::map<std::uint32_t, std::map<std::uint64_t, BgRoomCandidate>> candidateMapByInstance;

        for (std::uint32_t const instanceId : instItr->second)
        {
            Battleground* bg = sBattlegroundMgr->GetBattleground(instanceId, queueId);
            if (!bg || !bg->isBattleground())
                continue;
            if (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS)
                continue;

            std::uint32_t humansTotal = 0;
            std::vector<BgRoomCandidate>& candidates = candidatesByInstance[instanceId];
            std::map<std::uint64_t, BgRoomCandidate>& byGuid = candidateMapByInstance[instanceId];
            std::uint32_t evictableBots = 0;
            std::uint32_t totalBotsOnTeam = 0;

            for (auto const& [guid, data] : bg->GetPlayers())
            {
                if (!BotMgr::Instance().IsBot(guid))
                {
                    ++humansTotal;
                    continue;
                }
                if (data.Team != entry.team)
                    continue;
                Player* bot = BotMgr::Instance().FindBot(guid);
                auto const trackItr = s.bots.find(guid.GetCounter());
                Track const* track = trackItr != s.bots.end() ? &trackItr->second : nullptr;

                BgRoomCandidate candidate;
                candidate.guid = guid.GetCounter();
                candidate.freeBot = BotMgr::Instance().IsFreeBot(guid);
                candidate.groupedWithHuman = BotGroupedWithHuman(bot, bg, track);
                candidate.flagCarrier = BotCarriesWsgFlag(bot);
                candidate.inCombat = bot ? bot->IsInCombat() : false;
                candidate.leaving = track ? track->leaving : false;
                candidate.teleporting = !bot || bot->IsBeingTeleported();
                candidate.invitedOnly = false;
                FillCandidateScore(bg, bot, candidate);
                candidate.joinedAtMs = track ? track->insideSinceMs : 0;

                if (candidate.freeBot && !candidate.groupedWithHuman && !candidate.leaving)
                    ++totalBotsOnTeam;
                if (BgCanEvictBot(candidate))
                    ++evictableBots;
                candidates.push_back(candidate);
                byGuid[candidate.guid] = candidate;
            }

            // Invited bots holding seats in WAIT_JOIN or IN_PROGRESS count toward GetInvitedCount(team) before entering.
            for (auto const& [guidCounter, track] : s.bots)
            {
                if (!track.invited || track.inside || track.leaving || track.instance != instanceId)
                    continue;
                if (byGuid.count(guidCounter))
                    continue;
                ObjectGuid const guid = PlayerGuidOf(guidCounter);
                Player* bot = BotMgr::Instance().FindBot(guid);
                GroupQueueInfo qinfo{};
                Team const inviteTeam = queue.GetPlayerGroupInfoData(guid, &qinfo) ? qinfo.Team
                    : (bot ? Team(bot->GetTeam()) : TEAM_OTHER);
                if (inviteTeam != entry.team)
                    continue;

                BgRoomCandidate candidate;
                candidate.guid = guidCounter;
                candidate.freeBot = BotMgr::Instance().IsFreeBot(guid);
                candidate.groupedWithHuman = BotGroupedWithHuman(bot, nullptr, &track);
                candidate.flagCarrier = false;
                candidate.inCombat = false;
                candidate.leaving = track.leaving;
                candidate.teleporting = !bot || bot->IsBeingTeleported();
                candidate.invitedOnly = true;
                candidate.joinedAtMs = track.invitedAtMs ? track.invitedAtMs : track.queuedAtMs;

                if (candidate.freeBot && !candidate.groupedWithHuman && !candidate.leaving)
                    ++totalBotsOnTeam;
                if (BgCanEvictBot(candidate))
                    ++evictableBots;
                candidates.push_back(candidate);
                byGuid[candidate.guid] = candidate;
            }

            std::uint32_t const taken =
                std::max(bg->GetPlayersCountByTeam(entry.team), bg->GetInvitedCount(entry.team)) +
                reservedSeats[instanceId][side];

            BgInstanceRoomOption option;
            option.instanceId = instanceId;
            option.humansTotal = humansTotal;
            option.takenOnTeam = taken;
            option.maxPerTeam = bg->GetMaxPlayersPerTeam();
            option.evictableBots = evictableBots;
            option.totalBotsOnTeam = totalBotsOnTeam;
            options.push_back(option);
        }

        BgInstancePick const pick = BgPickInstanceForTeam(options, entry.need);
        std::string optionText;
        for (BgInstanceRoomOption const& option : options)
            optionText += " inst=" + std::to_string(option.instanceId) + ":taken=" + std::to_string(option.takenOnTeam) + "/" +
                std::to_string(option.maxPerTeam) + ",evictable=" + std::to_string(option.evictableBots) + ",bots=" +
                std::to_string(option.totalBotsOnTeam);
        if (!pick.instanceId)
        {
            NoteMakeRoomSkip(entry.keyGuid, std::string("reason=") + (pick.waitForBot ? "wait-for-bot" : "no-pick") + " need=" +
                std::to_string(entry.need) + optionText);
            if (pick.waitForBot)
                s.makeRoomRetry = true;
            else
                bucketHasUnaccommodated[bucket] = true;
            continue;
        }
        if (!pick.seatsToFree)
        {
            reservedSeats[pick.instanceId][side] += entry.need;
            continue;
        }

        std::vector<std::uint64_t> const victims = BgPickVictims(candidatesByInstance[pick.instanceId], pick.seatsToFree);
        if (victims.size() != pick.seatsToFree)
        {
            NoteMakeRoomSkip(entry.keyGuid, "reason=victims-short need=" + std::to_string(pick.seatsToFree) + " got=" +
                std::to_string(victims.size()) + optionText);
            bucketHasUnaccommodated[bucket] = true;
            continue;
        }

        auto const& byGuid = candidateMapByInstance[pick.instanceId];
        for (std::uint64_t const victimGuid : victims)
        {
            ObjectGuid const guid = PlayerGuidOf(victimGuid);
            Player* bot = BotMgr::Instance().FindBot(guid);
            if (!bot)
                continue;
            auto const trackItr = s.bots.find(victimGuid);
            Track logTrack;
            if (trackItr != s.bots.end())
                logTrack = trackItr->second;
            else
            {
                logTrack.name = bot->GetName();
                logTrack.listId = entry.listId;
                logTrack.bracket = entry.bracket;
                logTrack.instance = pick.instanceId;
            }

            auto const candItr = byGuid.find(victimGuid);
            bool const invitedOnly = candItr != byGuid.end() && candItr->second.invitedOnly;
            std::uint32_t const score = candItr != byGuid.end() ? BgBotScore(candItr->second) : 0;

            if (invitedOnly)
            {
                if (!SendPort(bot, entry.listId, false))
                    RemoveQueueSlots(bot, entry.listId, entry.bracket);
                LogEvent("leave", logTrack, "make-room", TeamWord(entry.team), pick.instanceId);
                TC_LOG_INFO("tortoisebots",
                    "TortoiseBots bg: make-room declined {} invite to {} instance {} ({} team, need={})",
                    bot->GetName(), BgMapName(entry.listId), pick.instanceId, TeamWord(entry.team), entry.need);
            }
            else
            {
                ClearBgObjective(bot);
                bot->LeaveBattleground(true, /*withoutDeserterDebuff*/ true);
                LogEvent("leave", logTrack, "make-room", TeamWord(entry.team), pick.instanceId);
                TC_LOG_INFO("tortoisebots",
                    "TortoiseBots bg: make-room removed {} from {} instance {} ({} team, score={}, need={})",
                    bot->GetName(), BgMapName(entry.listId), pick.instanceId, TeamWord(entry.team), score, entry.need);
            }
            if (trackItr != s.bots.end())
                s.bots.erase(trackItr);
        }

        reservedSeats[pick.instanceId][side] += entry.need;
        bucketsToSchedule.insert(bucket);
    }

    for (auto const& [listId, bracket] : bucketsToSchedule)
        sBattlegroundMgr->ScheduleQueueUpdate(0, QueueIdOf(listId), BattlegroundBracketId(bracket));

    for (auto const& bucket : demandBuckets)
        if (!bucketHasUnaccommodated[bucket])
            s.madeRoom.insert(bucket);
}

void FillHumanQueues(std::uint32_t now)
{
    State& s = S();
    if (!s.fillHumanQueues)
        return;
    std::vector<Demand> demands;
    for (auto const& [accountId, session] : sWorld->GetAllSessions())
    {
        if (!session || session->IsBot())
            continue;
        Player* player = session->GetPlayer();
        if (!player || !player->IsInWorld() || player->InBattleground() || !player->InBattlegroundQueue())
            continue;
        for (std::uint8_t i = 0; i < PLAYER_MAX_BATTLEGROUND_QUEUES; ++i)
        {
            BattlegroundQueueTypeId const queueId = player->GetBattlegroundQueueTypeId(i);
            if (queueId == BATTLEGROUND_QUEUE_NONE)
                continue;
            BgMapInfo const* map = PlayedMap(queueId.BattlemasterListId);
            if (!map)
                continue;
            BattlegroundTemplate const* templ =
                sBattlegroundMgr->GetBattlegroundTemplateByTypeId(BattlegroundTypeId(map->listId));
            if (!templ || templ->MapIDs.empty())
                continue;
            PVPDifficultyEntry const* bracket = DB2Manager::GetBattlegroundBracketByLevel(templ->MapIDs.front(), player->GetLevel());
            if (!bracket)
                continue;
            auto found = std::find_if(demands.begin(), demands.end(), [&](Demand const& demand)
            {
                return demand.listId == map->listId && demand.bracket == std::uint32_t(bracket->GetBracketId());
            });
            if (found == demands.end())
            {
                Demand demand;
                demand.listId = map->listId;
                demand.bracket = std::uint32_t(bracket->GetBracketId());
                demands.push_back(std::move(demand));
                found = demands.end() - 1;
            }
            if (std::find(found->humans.begin(), found->humans.end(), player->GetGUID()) == found->humans.end())
                found->humans.push_back(player->GetGUID());
        }
    }
    // A bucket no human waits in any more keeps no deficit: the next human there starts the window again and gets his line.
    for (auto itr = s.deficits.begin(); itr != s.deficits.end();)
    {
        std::uint32_t const listId = std::uint32_t(itr->first >> 40);
        std::uint32_t const bracket = std::uint32_t((itr->first >> 8) & 0xffffffffu);
        bool const demanded = std::any_of(demands.begin(), demands.end(), [&](Demand const& demand)
        {
            return demand.listId == listId && demand.bracket == bracket;
        });
        if (!demanded)
            itr = s.deficits.erase(itr);
        else
            ++itr;
    }
    if (demands.empty())
    {
        s.madeRoom.clear();
        ScheduleQueues(demands);
        return;
    }

    std::vector<ObjectGuid> guids = BotMgr::Instance().BotGuids();
    std::sort(guids.begin(), guids.end(), [](ObjectGuid const& a, ObjectGuid const& b)
    {
        return a.GetCounter() < b.GetCounter();
    });
    // D9: one view of the bots the module holds, each match once, and a bot queued below joins it at once: its bucket then holds
    // a reservation of its own (ownBucketCounted), so the instance cap never stops a human's own queue half-filled. A match
    // already running in the same bracket is a different count: the queue this fill serves may create the next one. A bucket whose
    // humans already went into their instance keeps its leftover entries uncounted: they wait for that match, not a new one.
    std::vector<BgTrackFact> tracks = TrackFacts();
    auto capsFor = [&](std::uint32_t listId, std::uint32_t bracket)
    {
        return BgCapsOfTracks(tracks, s.maxInstances, s.maxBots, listId, bracket);
    };

    for (Demand const& demand : demands)
    {
        if (s.madeRoom.count({ demand.listId, demand.bracket }) != 0)
            continue;
        BgMapInfo const* map = BgMapByList(demand.listId);
        // The candidate is checked against the bucket the human waits in, never its own level bracket: a bot of another level
        // would otherwise be queued into its own bracket while the human's queue stayed empty.
        PVPDifficultyEntry const* demandBracket =
            map && map->mapId ? DB2Manager::GetBattlegroundBracketById(map->mapId, BattlegroundBracketId(demand.bracket)) : nullptr;
        if (!map || !demandBracket)
            continue;
        BgBucketFacts bucket = BucketFacts(demand.listId, demand.bracket, now);
        std::uint32_t const target = bucket.target;
        std::uint32_t need[2];
        for (std::uint32_t side = 0; side < 2; ++side)
            need[side] = BgSideNeed(bucket, side);

        // Do not queue a half match: if a side that still needs bots has none of the opposite faction to meet, the queue cannot
        // form at the target and only holds pool bots. The deficit line below still fires.
        BgQueueCaps const bucketCaps = capsFor(demand.listId, demand.bracket);
        std::uint32_t available[2] = { 0, 0 };
        bool pairMissing = false;
        for (std::uint32_t side = 0; side < 2; ++side)
            available[side] = AvailableBots(guids, map, demandBracket, bucketCaps, side);
        for (std::uint32_t side = 0; side < 2; ++side)
            if (need[side] && need[1 - side] && available[1 - side] == 0)
                pairMissing = true;

        // The core starts a map only once both sides reach its own minimum (Alterac Valley: ten a side). A pool that can never
        // bring this bucket that far must not reserve bots: they would wait for a match that cannot start while a WSG or AB
        // queue in the same level range goes without them. The same holds for the shared Bg.MaxBots cap: both sides' shortfall to
        // that minimum must fit the bots the cap still allows, or the bucket would spend the cap on one side and still not start.
        // Reservations already made go back to the pool the same way.
        BattlegroundTemplate const* templ = sBattlegroundMgr->GetBattlegroundTemplateByTypeId(BattlegroundTypeId(demand.listId));
        std::uint32_t const coreMin =
            templ ? std::min<std::uint32_t>(templ->GetMinPlayersPerTeam(), templ->GetMaxPlayersPerTeam()) : 0;
        // An invitation in flight is not selectable for a new match (the core's CheckNormalMatch skips invited groups), so the gap
        // to the minimum is what the uninvited queue holds; the target still counts invitations so an instance is not overfilled.
        bool const canMatch = BgBucketCanMatch(coreMin, bucket.waiting[0], available[0], bucket.waiting[1], available[1]);
        std::uint32_t const budget = bucketCaps.maxBots > bucketCaps.botsInBattlegrounds
            ? bucketCaps.maxBots - bucketCaps.botsInBattlegrounds : 0;
        BgFillPlan plan = BgPlanFill(bucket, coreMin, budget);
        // The plan only sees what the bucket still needs. `.reload config` can lower Bg.MaxBots under reservations already made,
        // and a bucket that needs nothing more fits any budget: its own bots are charged against what the cap leaves it.
        std::uint32_t const heldElsewhere = bucketCaps.botsInBattlegrounds > bucket.heldBots
            ? bucketCaps.botsInBattlegrounds - bucket.heldBots : 0;
        std::uint32_t const bucketCap = bucketCaps.maxBots > heldElsewhere ? bucketCaps.maxBots - heldElsewhere : 0;
        BgBucketCharge const charge = BgChargeBucket(bucket, coreMin, bucketCap);
        std::uint32_t const releaseTotal = charge.release[0] + charge.release[1];
        bool const fillable = canMatch && plan.fit && charge.fit && !releaseTotal;
        if (!fillable)
        {
            // A bucket the pool cannot fill, or whose remaining minimum the cap cannot pay, gives every waiting bot back. One that
            // only sits over a lowered cap gives back the margin above the core minimum, side by side, so a pair that can still
            // start keeps its bots.
            bool const marginsOnly = canMatch && plan.fit && charge.fit;
            ReleaseBucketReservations(demand.listId, demand.bracket, canMatch ? "max-bots" : "unfillable",
                marginsOnly ? charge.release : nullptr);
            // The released bots are back in the pool and hold none of the cap: a later demand in this pass reads the fresh view.
            tracks = TrackFacts();
            bucket = BucketFacts(demand.listId, demand.bracket, now);
            for (std::uint32_t side = 0; side < 2; ++side)
                need[side] = BgSideNeed(bucket, side);
        }

        BattlegroundQueueTypeId const queueId =
            BattlegroundMgr::BGQueueTypeId(uint16(demand.listId), BattlegroundQueueIdType::Battleground, false, 0);
        for (std::uint32_t side = 0; side < 2; ++side)
        {
            std::uint64_t const key = DeficitKey(demand.listId, demand.bracket, side);
            std::uint32_t queued = 0;
            // The plan pays both core minimums before the margin, so a tight cap never queues one side alone.
            std::uint32_t const want = std::min(need[side], plan.side[side]);
            if (want && !pairMissing && fillable)
            {
                for (ObjectGuid const guid : guids)
                {
                    if (queued >= want || !HumanBgSideWantsBot(want - queued, queued))
                        break;
                    Player* player = BotMgr::Instance().FindBot(guid);
                    if (!player || TeamIndex(player->GetTeam()) != side)
                        continue;
                    BgQueueCaps const caps = capsFor(demand.listId, demand.bracket);
                    BgQueueFacts facts;
                    FillFacts(player, map, demandBracket, caps, facts);
                    if (BgQueueRefusalOf(facts) != BgRefusal::None)
                        continue;
                    WorldSession* session = player->GetSession();
                    if (!session)
                        continue;
                    std::string const name = player->GetName();
                    session->JoinBattlegroundQueue(queueId);
                    if (!player->InBattlegroundQueueForBattlegroundQueueType(queueId))
                    {
                        TC_LOG_INFO("tortoisebots", "TortoiseBots bg: pool bot {} was refused the {} queue: {}", name,
                            BgMapName(demand.listId), BgRefusalName(BgQueueRefusalOf(facts)));
                        continue;
                    }
                    Track& track = s.bots[guid.GetCounter()];
                    track.name = name;
                    track.listId = demand.listId;
                    track.bracket = demand.bracket;
                    track.weQueued = true;
                    track.ours = true;
                    track.autonomous = false;
                    track.follower = ObjectGuid::Empty;
                    track.masterAtQueue = ObjectGuid::Empty;
                    track.serves = demand.humans;
                    track.queuedAtMs = now;
                    track.invited = false;
                    track.inviteDeadlineMs = 0;
                    track.invitedAtMs = 0;
                    track.instance = 0;
                    track.inside = false;
                    track.leaving = false;
                    track.orphanSinceMs = 0;
                    LogEventImpl("queue", track, "", TeamWord(player->GetTeam()));
                    ++queued;
                    BgTrackFact fact;
                    fact.listId = demand.listId;
                    fact.bracket = demand.bracket;
                    fact.state = BgTrackState::Queued;
                    tracks.push_back(fact);
                }
            }

            std::uint32_t const remaining = need[side] > queued ? need[side] - queued : 0;
            if (!remaining)
            {
                s.deficits.erase(key);
                continue;
            }
            Deficit& deficit = s.deficits[key];
            if (!deficit.sinceMs)
                deficit.sinceMs = now;
            if (deficit.told || now - deficit.sinceMs < kBgDeficitMs)
                continue;
            deficit.told = true;
            std::string const sideWord = side == 0 ? "Alliance" : "Horde";
            // One line to every human waiting in this queue and bracket, naming the side that is short and what it holds.
            std::uint32_t const have = std::min(target, BgSideHeld(bucket, side) + queued);
            for (ObjectGuid const guid : demand.humans)
            {
                Player* human = ObjectAccessor::FindConnectedPlayer(guid);
                if (!human || !human->GetSession() || human->GetSession()->IsBot())
                    continue;
                PVPDifficultyEntry const* own = DB2Manager::GetBattlegroundBracketByLevel(map->mapId, human->GetLevel());
                if (!own || std::uint32_t(own->GetBracketId()) != demand.bracket)
                    continue;
                ChatHandler(human->GetSession()).SendSysMessage(Trinity::StringFormat(
                    "TortoiseBots: not enough {} bots for levels {}-{}: {} of {}", sideWord, own->MinLevel, own->MaxLevel,
                    have, target));
            }
        }
    }

    s.madeRoom.clear();
    ScheduleQueues(demands);
}

// The caps of one bucket the autonomous seeder reads: the world's tracks, with the seeder's own instance budget and the bucket's
// running match allowed to take a top-up even at that budget.
BgQueueCaps SeedCaps(std::vector<BgTrackFact> const& tracks, std::uint32_t listId, std::uint32_t bracket, bool running)
{
    BgQueueCaps caps = BgCapsOfTracks(tracks, BgSeedInstances(S().maxInstances, S().autonomousMaxInstances), S().maxBots,
        listId, bracket);
    caps.ownBucketRunning = running;
    return caps;
}

// One (list, bracket) the seeder can keep fed: the module's bots it holds per side, and whether a match of the bracket exists
// (inside or invited: a track with an instance has one; a queued reservation does not).
struct SeedBucket
{
    std::uint32_t held[2] = { 0, 0 };
    bool running = false;
};

// The physical room a running bucket has per side: everyone inside and every outstanding invitation counts, humans and module bots
// alike (the core's own free-slot gate), so a match already at its team size never takes a top-up that would open a second
// instance. Every instance the bucket's tracked bots name is summed (a bracket normally has one).
struct SeedRoom
{
    std::uint32_t free[2] = { 0, 0 };
};

SeedRoom SeedRoomOf(std::uint32_t listId, std::uint32_t bracket)
{
    SeedRoom room;
    std::set<std::uint32_t> instances;
    for (auto const& [guid, track] : S().bots)
        if (track.ours && track.listId == listId && track.bracket == bracket && track.instance)
            instances.insert(track.instance);
    BattlegroundQueueTypeId const queueId = QueueIdOf(listId);
    for (std::uint32_t const instance : instances)
    {
        Battleground* battleground = sBattlegroundMgr->GetBattleground(instance, queueId);
        if (!battleground)
            continue;
        for (std::uint32_t side = 0; side < 2; ++side)
        {
            Team const team = side == 0 ? ALLIANCE : HORDE;
            std::uint32_t const taken = std::max(battleground->GetInvitedCount(team),
                battleground->GetPlayersCountByTeam(team));
            room.free[side] += Battleground::PhysicalRoom(taken, battleground->GetMaxPlayersPerTeam());
        }
    }
    return room;
}

// Autonomous (bot-only) seeding: see BgPlanAutonomousSeed. With Bg.Autonomous on and no human waiting, one bracket per played map is
// kept at the fill target: the bracket the module already holds bots in first (so a running match is topped up), otherwise the
// bracket with the most free, ungrouped bots on both sides. Five bots a side per pass, the same pace as the human fill, and every
// candidate goes through the same BgQueueRefusalOf (free, ungrouped, not queued/in a match/in a run/in LFG, no Deserter, in bracket,
// not in combat, under the instance and bot caps).
void SeedAutonomousQueues(std::uint32_t now)
{
    State& s = S();
    if (!s.autonomous || !s.maxInstances || !s.autonomousMaxInstances || !s.maxBots)
        return;
    if (!HumanBuckets().empty())
        return;                                     // a human waits: the human fill owns queueing then

    std::vector<ObjectGuid> guids = BotMgr::Instance().BotGuids();
    std::sort(guids.begin(), guids.end(), [](ObjectGuid const& a, ObjectGuid const& b)
    {
        return a.GetCounter() < b.GetCounter();
    });
    std::vector<BgTrackFact> tracks = TrackFacts();
    std::vector<Demand> seeded;

    for (std::uint32_t listId : { kWsgListId, kAbListId, kAvListId })
    {
        BgMapInfo const* map = PlayedMap(listId);
        BattlegroundTemplate const* templ = sBattlegroundMgr->GetBattlegroundTemplateByTypeId(BattlegroundTypeId(listId));
        if (!map || !templ || templ->MapIDs.empty())
            continue;
        std::uint32_t const maxPerTeam = templ->GetMaxPlayersPerTeam();
        std::uint32_t const moduleMin = map->kind == BgMapKind::Av ? s.avMinPerTeam : s.minPerTeam;
        std::uint32_t const minimum = BgSideMin(moduleMin, templ->GetMinPlayersPerTeam(), maxPerTeam);
        std::uint32_t const target = HumanBgSideTarget(minimum, maxPerTeam);

        // The module's bots already in this map, by bracket and side. A bucket holding bots is the one the seeder keeps fed, so a
        // running match is topped up instead of a second bracket being seeded.
        std::map<std::uint32_t, SeedBucket> buckets;
        for (auto const& [guid, track] : s.bots)
        {
            if (!track.ours || track.listId != listId)
                continue;
            Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
            if (!player)
                continue;
            SeedBucket& held = buckets[track.bracket];
            ++held.held[TeamIndex(player->GetTeam())];
            held.running = held.running || track.instance != 0;
        }

        bool chosen = false;
        std::uint32_t bracket = 0;
        SeedBucket bucket;
        if (!buckets.empty())
        {
            std::uint32_t best = 0;
            for (auto const& [id, held] : buckets)
            {
                std::uint32_t const total = held.held[0] + held.held[1];
                if (total > best)
                {
                    best = total;
                    bracket = id;
                    bucket = held;
                    chosen = true;
                }
            }
        }
        else
        {
            // No bucket holds a bot: the bracket that can field the module's minimum pair with the most free bots wins. Ties go to
            // the lower bracket id (the map iterates in order).
            std::uint32_t best = 0;
            for (std::uint32_t id = 0; id < MAX_BATTLEGROUND_BRACKETS; ++id)
            {
                PVPDifficultyEntry const* entry = DB2Manager::GetBattlegroundBracketById(map->mapId, BattlegroundBracketId(id));
                if (!entry)
                    continue;
                BgAutonomousSeedFacts facts;
                facts.autonomous = true;
                facts.mapPlayed = true;
                facts.minimum = minimum;
                facts.target = target;
                BgQueueCaps const caps = SeedCaps(tracks, listId, id, false);
                for (std::uint32_t side = 0; side < 2; ++side)
                    facts.available[side] = AvailableBots(guids, map, entry, caps, side, true);
                if (!BgPlanAutonomousSeed(facts).seed)
                    continue;
                std::uint32_t const total = facts.available[0] + facts.available[1];
                if (total > best)
                {
                    best = total;
                    bracket = id;
                    bucket = SeedBucket{};
                    chosen = true;
                }
            }
        }
        if (!chosen)
            continue;

        PVPDifficultyEntry const* entry = DB2Manager::GetBattlegroundBracketById(map->mapId, BattlegroundBracketId(bracket));
        if (!entry)
            continue;
        BgQueueCaps const caps = SeedCaps(tracks, listId, bracket, bucket.running);
        BgAutonomousSeedFacts facts;
        facts.autonomous = true;
        facts.mapPlayed = true;
        facts.minimum = minimum;
        facts.target = target;
        facts.held[0] = bucket.held[0];
        facts.held[1] = bucket.held[1];
        facts.opening = !bucket.running;
        facts.budget = caps.maxBots > caps.botsInBattlegrounds ? caps.maxBots - caps.botsInBattlegrounds : 0;
        if (bucket.running)
        {
            SeedRoom const room = SeedRoomOf(listId, bracket);
            facts.freeSeats[0] = room.free[0];
            facts.freeSeats[1] = room.free[1];
        }
        for (std::uint32_t side = 0; side < 2; ++side)
            facts.available[side] = AvailableBots(guids, map, entry, caps, side, true);
        BgAutonomousSeedPlan const plan = BgPlanAutonomousSeed(facts);
        if (!plan.seed)
        {
            // A new match whose combined floor no longer fits Bg.MaxBots cannot start: its waiting seeds go back to the pool
            // instead of holding the cap for the queue timeout.
            if (plan.budgetShort)
            {
                ReleaseBucketReservations(listId, bracket, "max-bots", nullptr, true);
                tracks = TrackFacts();
            }
            continue;
        }

        BattlegroundQueueTypeId const queueId = QueueIdOf(listId);
        bool queuedAny = false;
        for (std::uint32_t side = 0; side < 2; ++side)
        {
            std::uint32_t queued = 0;
            std::uint32_t const want = plan.side[side];
            for (ObjectGuid const guid : guids)
            {
                if (queued >= want || !HumanBgSideWantsBot(want - queued, queued))
                    break;
                Player* player = BotMgr::Instance().FindBot(guid);
                if (!player || TeamIndex(player->GetTeam()) != side || player->GetGroup())
                    continue;
                BgQueueFacts qfacts;
                FillFacts(player, map, entry, SeedCaps(tracks, listId, bracket, bucket.running), qfacts);
                if (BgQueueRefusalOf(qfacts) != BgRefusal::None)
                    continue;
                WorldSession* session = player->GetSession();
                if (!session)
                    continue;
                std::string const name = player->GetName();
                session->JoinBattlegroundQueue(queueId);
                if (!player->InBattlegroundQueueForBattlegroundQueueType(queueId))
                {
                    TC_LOG_INFO("tortoisebots", "TortoiseBots bg: pool bot {} was refused the {} bot-only queue: {}", name,
                        BgMapName(listId), BgRefusalName(BgQueueRefusalOf(qfacts)));
                    continue;
                }
                Track& track = s.bots[guid.GetCounter()];
                track.name = name;
                track.listId = listId;
                track.bracket = bracket;
                track.weQueued = true;
                track.ours = true;
                track.autonomous = true;
                track.follower = ObjectGuid::Empty;
                track.masterAtQueue = ObjectGuid::Empty;
                track.serves.clear();
                track.queuedAtMs = now;
                track.invited = false;
                track.inviteDeadlineMs = 0;
                track.invitedAtMs = 0;
                track.instance = 0;
                track.inside = false;
                track.leaving = false;
                track.orphanSinceMs = 0;
                LogEventImpl("queue", track, "autonomous", TeamWord(player->GetTeam()));
                ++queued;
                BgTrackFact fact;
                fact.listId = listId;
                fact.bracket = bracket;
                fact.state = BgTrackState::Queued;
                tracks.push_back(fact);
                queuedAny = true;
            }
        }
        if (queuedAny)
        {
            Demand demand;
            demand.listId = listId;
            demand.bracket = bracket;
            seeded.push_back(std::move(demand));
        }
    }
    if (!seeded.empty())
        ScheduleQueues(seeded);
}

// `.tb bg status` helpers.
struct InstanceView
{
    std::uint32_t mapId = 0;
    std::uint32_t listId = 0;
    std::uint32_t instance = 0;
    std::uint32_t alliance = 0;
    std::uint32_t horde = 0;
    std::uint32_t humansAlliance = 0;
    std::uint32_t humansHorde = 0;
    std::uint32_t scoreAlliance = 0;
    std::uint32_t scoreHorde = 0;
    std::int32_t status = 0;
};

} // namespace

void LoadConfig()
{
    State& s = S();
    bool const wasEnabled = s.enabled;
    bool const wasAvTactics = s.avTactics;
    bool const wasOn[4] = { s.mapOn[0], s.mapOn[1], s.mapOn[2], s.mapOn[3] };
    // Random can stop playing without its token changing: removing `av` while `random` stays listed leaves the queue with a map
    // the core can pick and this round no longer fills.
    bool const wasRandomPlayed = BgMapDataLoaded() && PlayedMap(kRandomListId) != nullptr;
    s.configured = true;
    s.enabled = sConfigMgr->GetIntDefault("TortoiseBots.Bg.Enable", 1) != 0;
    s.fillHumanQueues = sConfigMgr->GetIntDefault("TortoiseBots.Bg.FillHumanQueues", 1) != 0;
    s.autonomous = sConfigMgr->GetIntDefault("TortoiseBots.Bg.Autonomous", 0) != 0;
    s.makeRoomForPlayers = sConfigMgr->GetIntDefault("TortoiseBots.Bg.MakeRoomForPlayers", 1) != 0;
    if (!s.makeRoomForPlayers)
    {
        s.makeRoomRetry = false;
        s.madeRoom.clear();
    }
    s.minPerTeam = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Bg.MinPlayersPerTeam", 5), 0, 40));
    s.avMinPerTeam = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Bg.Av.MinPlayersPerTeam", 10), 0, 40));
    s.avTactics = sConfigMgr->GetIntDefault("TortoiseBots.Bg.Av.Tactics", 1) != 0;
    s.maxInstances = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Bg.MaxInstancesWithBots", 2), 0, 50));
    std::int32_t const autonomousMax = std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Bg.AutonomousMaxInstances", 1), 0, 50);
    s.autonomousMaxInstances = BgSeedInstances(s.maxInstances, std::uint32_t(autonomousMax));
    if (s.autonomousMaxInstances != std::uint32_t(autonomousMax))
        TC_LOG_WARN("tortoisebots",
            "TortoiseBots bg: TortoiseBots.Bg.AutonomousMaxInstances {} must stay below TortoiseBots.Bg.MaxInstancesWithBots {}; using {}",
            autonomousMax, s.maxInstances, s.autonomousMaxInstances);
    s.maxBots = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Bg.MaxBots", 50), 0, 2000));
    s.maxMinutes = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Bg.MaxMinutes", 45), 1, 240));

    bool maps[4] = { false, false, false, false };
    std::string const spec = sConfigMgr->GetStringDefault("TortoiseBots.Bg.Maps", "wsg,ab");
    std::string token;
    auto apply = [&](std::string const& word)
    {
        if (word == "wsg")
            maps[0] = true;
        else if (word == "ab")
            maps[1] = true;
        else if (word == "av")
            maps[2] = true;
        else if (word == "random")
            maps[3] = true;
        else if (!word.empty())
            TC_LOG_WARN("tortoisebots", "TortoiseBots bg: unknown map '{}' in TortoiseBots.Bg.Maps (wsg, ab, av, random)", word);
    };
    for (char const c : spec)
    {
        if (c == ',' || c == ' ' || c == '\t')
        {
            apply(token);
            token.clear();
        }
        else
            token.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    }
    apply(token);
    s.mapOn[0] = maps[0];
    s.mapOn[1] = maps[1];
    s.mapOn[2] = maps[2];
    s.mapOn[3] = maps[3];
    // `.reload config` can drop a map: its queue entries are the module's and go back through the core's own calls, so no bot
    // keeps waiting for, or takes an invitation to, a map the round no longer plays. A match already running finishes.
    std::uint32_t const listIds[4] = { kWsgListId, kAbListId, kAvListId, kRandomListId };
    for (int slot = 0; slot < 4; ++slot)
        if (wasOn[slot] && !s.mapOn[slot])
            DrainMap(listIds[slot]);
    if (wasRandomPlayed && s.mapOn[3] && !PlayedMap(kRandomListId))
        DrainMap(kRandomListId);
    // Turning the round off must not leave a bot with the last objective's leash point or an active objective walk. Turning only
    // Alterac Valley's tactics off clears the AV matches; a WSG or AB match keeps playing while the round is on.
    bool const clearAll = wasEnabled && !s.enabled;
    if (clearAll || (wasAvTactics && !s.avTactics))
    {
        for (auto const& [guid, track] : s.bots)
        {
            if (!track.inside)
                continue;
            Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
            if (!player)
                continue;
            if (clearAll || player->GetMapId() == kAvMapId)
                ClearBgObjective(player);
        }
    }
}

bool Enabled()
{
    State& s = S();
    if (!s.configured)
        LoadConfig();
    return s.enabled;
}

bool AvTactics()
{
    State& s = S();
    if (!s.configured)
        LoadConfig();
    return s.avTactics;
}

void LogObjectiveEvent(Player* player, char const* kind, char const* why, std::int32_t node)
{
    if (!player)
        return;
    State& s = S();
    auto const found = s.bots.find(player->GetGUID().GetCounter());
    if (found == s.bots.end())
        return;
    LogEventImpl(kind, found->second, why, TeamWord(player->GetBGTeam()), found->second.instance, -1, node);
}

bool Update(std::uint32_t diff)
{
    State& s = S();
    if (!s.configured)
        LoadConfig();
    if (!s.enabled)
        return false;
    s.accMs += diff;
    if (s.accMs < 1000)
        return false;
    s.accMs = 0;
    std::uint32_t const now = NowMs();
    TickBots(now);
    s.fillAccMs += 1000;
    if (s.fillAccMs >= kHumanBgDemandIntervalMs)
    {
        s.fillAccMs = 0;
        MakeRoomForPlayers(now);
        FillHumanQueues(now);
        SeedAutonomousQueues(now);
    }
    else if (s.makeRoomRetry)
        MakeRoomForPlayers(now);
    return true;
}

namespace
{

class BgPlayerScript final : public PlayerScript
{
public:
    BgPlayerScript() : PlayerScript("tortoisebots_bg") { }

    void OnBattlegroundQueueJoin(Player* player, uint32 bgTypeId, uint8 bracketId) override
    {
        if (!Enabled() || !player)
            return;
        // A human just joined: the fill runs on the next tick instead of waiting out the 5 s check. A bot's own join (a bot
        // group leader) is not a human demand.
        if (BotMgr::Instance().IsBot(player->GetGUID()))
            return;
        // Bg.Enable stays inert for a map the round does not play (AV unless Bg.Maps lists it, random): the fill has nothing to
        // queue there, and the tracking below would only take the bots out of a queue whose invitations are never answered.
        BgMapInfo const* map = PlayedMap(bgTypeId);
        if (!map)
            return;
        State& s = S();
        s.fillAccMs = kHumanBgDemandIntervalMs;
        // The core's group join queues every member of the human's party, bots included, with no hook per member: track them here
        // so a bot whose human leaves the queue, logs out or lets it go leaves with him (D5), even if no invitation ever comes.
        Group* group = player->GetGroup();
        if (!group)
            return;
        std::uint32_t const now = NowMs();
        for (GroupReference const& reference : group->GetMembers())
        {
            Player* member = reference.GetSource();
            if (!member || member == player || !BotMgr::Instance().IsBot(member->GetGUID()))
                continue;
            Track& track = s.bots[member->GetGUID().GetCounter()];
            if (track.inside)
                continue;
            track.name = member->GetName();
            track.listId = bgTypeId;
            track.bracket = bracketId;
            track.weQueued = false;
            track.ours = false;
            track.autonomous = false;
            track.instance = 0;
            track.follower = player->GetGUID();
            track.masterAtQueue = BotMgr::Instance().MasterOf(member->GetGUID());
            track.queuedAtMs = now;
            track.invited = false;
            track.inviteDeadlineMs = 0;
            track.invitedAtMs = 0;
            track.leaving = false;
            track.orphanSinceMs = 0;
        }
    }

    void OnBattlegroundInvite(Player* player, uint32 instanceId, uint32 bgTypeId) override
    {
        if (!Enabled() || !player || !BotMgr::Instance().IsBot(player->GetGUID()))
            return;
        // A random match's hook names the picked map; the queue the bot joined is the one its track and caps follow.
        BattlegroundQueueTypeId const queued = InvitedQueueType(player, instanceId);
        std::uint32_t const listId = queued != BATTLEGROUND_QUEUE_NONE ? queued.BattlemasterListId : bgTypeId;
        BgMapInfo const* map = PlayedMap(listId);
        if (!map)
            return;
        State& s = S();
        ObjectGuid const guid = player->GetGUID();
        Track& track = s.bots[guid.GetCounter()];
        if (track.invited)
            return;
        std::uint32_t const now = NowMs();
        track.name = player->GetName();
        track.listId = listId;
        PVPDifficultyEntry const* bracket = BracketOf(map, player);
        track.bracket = bracket ? std::uint32_t(bracket->GetBracketId()) : 0;
        track.invited = true;
        track.inviteDueMs = now + BgAcceptDelayMs(rand32());
        track.invitedAtMs = now;
        track.inviteDeadlineMs = now + kInviteWindowMs;
        GroupQueueInfo info{};
        if (sBattlegroundMgr->GetBattlegroundQueue(QueueIdOf(listId)).GetPlayerGroupInfoData(guid, &info) && info.RemoveInviteTime)
            track.inviteDeadlineMs = info.RemoveInviteTime;
        track.inside = false;
        track.leaving = false;
        track.instance = instanceId;
        track.ours = BotMgr::Instance().IsFreeBot(guid);
        // A bound bot invited without the group-join track (the module was reloaded, or its leader was a bot) still follows its
        // master; a bot with no human is not this rule's.
        if (track.follower.IsEmpty())
        {
            track.follower = BotMgr::Instance().MasterOf(guid);
            track.masterAtQueue = track.follower;
        }
    }

    void OnBattlegroundPortFailed(Player* player, uint8 reason, uint32 /*instanceId*/) override
    {
        if (!Enabled() || !player || !BotMgr::Instance().IsBot(player->GetGUID()))
            return;
        State& s = S();
        auto itr = s.bots.find(player->GetGUID().GetCounter());
        if (itr == s.bots.end() || !itr->second.invited)
            return;
        itr->second.invited = false;
        itr->second.inviteDeadlineMs = 0;
        itr->second.invitedAtMs = 0;
        LogEvent("leave", itr->second, Trinity::StringFormat("port-failed:{}", uint32(reason)).c_str());
    }
};

// The core's own creation hook (WorldScript::CanCreateBattleground, called from BattlegroundQueue.cpp after the free-slot fill):
// the one place to hold a match back until the fill has queued the target and to refuse a bot-only instance.
class BgWorldScript final : public WorldScript
{
public:
    BgWorldScript() : WorldScript("tortoisebots_bg_veto") { }

    bool CanCreateBattleground(uint32 battlemasterListId, uint8 bracketId) override
    {
        return CanCreate(battlemasterListId, bracketId);
    }
};

} // namespace

void RegisterScripts()
{
    new BgPlayerScript();
    new BgWorldScript();
}

std::vector<std::string> Status()
{
    State& s = S();
    if (!s.configured)
        LoadConfig();
    std::vector<std::string> lines;
    std::uint32_t queued = 0, inside = 0;
    for (auto const& [guid, track] : s.bots)
    {
        if (track.inside)
            ++inside;
        else
            ++queued;
    }
    std::string maps;
    char const* const mapNames[4] = { "wsg", "ab", "av", "random" };
    for (int i = 0; i < 4; ++i)
    {
        if (!s.mapOn[i])
            continue;
        maps += (maps.empty() ? "" : ",") + std::string(mapNames[i]);
    }
    lines.push_back(Trinity::StringFormat(
        "bg: enabled={} maps={} fill={} autonomous={} make_room={} min_per_team={} av_min_per_team={} max_instances={} max_bots={} max_minutes={} queued={} inside={} events={}",
        s.enabled ? 1 : 0, maps.empty() ? "-" : maps, s.fillHumanQueues ? 1 : 0, s.autonomous ? 1 : 0,
        s.makeRoomForPlayers ? 1 : 0, s.minPerTeam, s.avMinPerTeam, s.maxInstances, s.maxBots, s.maxMinutes, queued,
        inside, s.events.size()));

    if (!BgMapDataLoaded())
        lines.push_back("bg maps: not loaded yet (the world is still starting)");
    else
    {
        std::string mapLine = "bg maps:";
        for (std::uint32_t listId : { kWsgListId, kAbListId, kAvListId, kRandomListId })
        {
            BgMapInfo const* map = BgMapByList(listId);
            if (!map)
                continue;
            if (map->kind == BgMapKind::Wsg)
                mapLine += Trinity::StringFormat(" wsg map=489 list=2 enabled={} stands=2", map->enabled ? 1 : 0);
            else if (map->kind == BgMapKind::Ab)
                mapLine += Trinity::StringFormat(" ab map=529 list=3 enabled={} nodes={}", map->enabled ? 1 : 0,
                    map->nodesLoaded);
            else if (map->kind == BgMapKind::Av)
                mapLine += Trinity::StringFormat(" av map=30 list=1 enabled={} nodes={}", map->enabled ? 1 : 0,
                    map->avNodesLoaded);
            else if (map->kind == BgMapKind::Random)
            {
                std::string picks;
                for (std::uint32_t mapId : map->randomMaps)
                    picks += (picks.empty() ? "" : ",") + std::to_string(mapId);
                // The data checks run at boot; Bg.Maps is read here, so the row says why random is off right now.
                std::string why = map->offWhy;
                if (why.empty() && !s.mapOn[3])
                    why = "random not in Bg.Maps";
                if (why.empty())
                    why = RandomMapsMissing(*map);
                mapLine += Trinity::StringFormat(" random list=32 map={} enabled={} maps={}", map->mapId, why.empty() ? 1 : 0,
                    picks.empty() ? "-" : picks);
                if (!why.empty())
                    mapLine += " random off: " + why;
            }
        }
        lines.push_back(std::move(mapLine));
    }

    // Instances holding bots, one view each, with the per-side humans and bots and the world-state score.
    std::map<std::pair<std::uint32_t, std::uint32_t>, InstanceView> views;
    for (auto const& [guid, track] : s.bots)
    {
        if (!track.inside)
            continue;
        Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        Battleground* battleground = player ? player->GetBattleground() : nullptr;
        if (!player || !battleground)
            continue;
        auto const key = std::make_pair(battleground->GetMapId(), battleground->GetInstanceID());
        auto found = views.find(key);
        if (found == views.end())
        {
            InstanceView view;
            view.mapId = battleground->GetMapId();
            view.listId = MatchListId(battleground);
            view.instance = battleground->GetInstanceID();
            view.status = std::int32_t(battleground->GetStatus());
            Map* map = player->GetMap();
            BgMapInfo const* info = BgMapByMapId(view.mapId);
            if (info && info->kind == BgMapKind::Wsg)
            {
                int32 const alliance = map ? WorldStateMgr::GetValue(kWsgCapturesAlliance, map) : 0;
                int32 const horde = map ? WorldStateMgr::GetValue(kWsgCapturesHorde, map) : 0;
                view.scoreAlliance = std::uint32_t(alliance > 0 ? alliance : 0);
                view.scoreHorde = std::uint32_t(horde > 0 ? horde : 0);
            }
            else if (info && info->kind == BgMapKind::Ab)
            {
                int32 const alliance = map ? WorldStateMgr::GetValue(kAbResourcesAlliance, map) : 0;
                int32 const horde = map ? WorldStateMgr::GetValue(kAbResourcesHorde, map) : 0;
                view.scoreAlliance = std::uint32_t(alliance > 0 ? alliance : 0);
                view.scoreHorde = std::uint32_t(horde > 0 ? horde : 0);
            }
            else if (info && info->kind == BgMapKind::Av)
            {
                int32 const alliance = map ? WorldStateMgr::GetValue(kAvScoreAlliance, map) : 0;
                int32 const horde = map ? WorldStateMgr::GetValue(kAvScoreHorde, map) : 0;
                view.scoreAlliance = std::uint32_t(alliance > 0 ? alliance : 0);
                view.scoreHorde = std::uint32_t(horde > 0 ? horde : 0);
            }
            found = views.emplace(key, view).first;
        }
    }
    for (auto& [key, view] : views)
    {
        Player* sample = nullptr;
        for (auto const& [guid, track] : s.bots)
        {
            if (!track.inside || track.instance != view.instance)
                continue;
            Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
            if (player && player->GetBattleground() && player->GetBattleground()->GetMapId() == view.mapId)
            {
                sample = player;
                break;
            }
        }
        Battleground* battleground = sample ? sample->GetBattleground() : nullptr;
        if (battleground)
        {
            for (auto const& [guid, data] : battleground->GetPlayers())
            {
                bool const bot = BotMgr::Instance().IsBot(guid);
                bool const alliance = data.Team == ALLIANCE;
                if (alliance)
                    (bot ? view.alliance : view.humansAlliance) += 1;
                else
                    (bot ? view.horde : view.humansHorde) += 1;
            }
        }
        BgMapInfo const* pickedMap = BgMapByMapId(view.mapId);
        lines.push_back(Trinity::StringFormat(
            "bg instance={} list={} map={} status={} score={}-{} alliance={}h+{}b horde={}h+{}b", view.instance,
            view.listId, pickedMap ? pickedMap->name : "-", StatusWord(view.status), std::to_string(view.scoreAlliance),
            std::to_string(view.scoreHorde), view.humansAlliance, view.alliance, view.humansHorde, view.horde));
    }

    for (auto const& [guid, track] : s.bots)
    {
        Player* player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        if (!player)
            continue;
        if (track.inside)
        {
            std::uint32_t const now = NowMs();
            std::string const age = track.lastMoveMs ? std::to_string((now - track.lastMoveMs) / 1000) + "s" : "-";
            char const* role = "-";
            char const* objective = "-";
            char const* why = "-";
            std::int32_t node = -1;
            // The round that plays the match the bot is in answers, not the list it queued in: a WSG or AB match a random queue
            // handed out plays its objectives too.
            BgMapInfo const* matchMap = BgMapByMapId(player->GetMapId());
            if (s.enabled && matchMap && matchMap->kind == BgMapKind::Wsg)
                WsgBotActivity(guid, role, objective, why, node);
            else if (s.enabled && matchMap && matchMap->kind == BgMapKind::Ab)
                AbBotActivity(guid, role, objective, why, node);
            std::string const nodeWord = node >= 0 ? std::to_string(node) : "-";
            lines.push_back(Trinity::StringFormat(
                "bg bot={} role={} objective={} map={} instance={} team={} alive={} move_age={} why={} node={}",
                player->GetName(), role, objective, matchMap ? matchMap->name : "-", track.instance,
                TeamWord(player->GetBGTeam()), player->IsAlive() ? 1 : 0, age, why, nodeWord));
        }
        else
        {
            std::uint32_t const now = NowMs();
            std::string const since = track.queuedAtMs ? std::to_string((now - track.queuedAtMs) / 1000) + "s" : "-";
            lines.push_back(Trinity::StringFormat(
                "bg queued bot={} map={} bracket={} since={} invited={}", player->GetName(), BgMapName(track.listId),
                LevelRange(BgMapByList(track.listId) ? BgMapByList(track.listId)->mapId : 0, player->GetLevel()),
                track.weQueued ? since : std::string("-"), track.invited ? 1 : 0));
        }
    }
    return lines;
}

EventPage Events(std::uint32_t since)
{
    State& s = S();
    EventPage page;
    if (s.events.empty())
        return page;
    page.oldest = s.events.front().seq;
    page.last = s.events.back().seq;
    for (BgEvent const& event : s.events)
        if (event.seq > since)
            page.lines.push_back(EventLine(event));
    return page;
}

} // namespace bg
} // namespace TortoiseBots
