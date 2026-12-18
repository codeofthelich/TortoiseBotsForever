// The addon roster verbs (TBF #130 piece f-roster). `roster` and `list` send
// the full TB-shaped reply (roster stream, ALTBOTS, the f-info CC_ASSIGN
// stream, the empty CLAIMED stream, BOTSTATE, then the
// VERSION/PROTO/LATEST/VERBS/CAPS/TRANSPORT trailer); `alts` sends the
// away-alt summary only. The rows are the same bots `.bot who` shows the
// caller (RosterVisible over the pure rule); a GM sees what a player sees.
// `list` aliases `roster` here: TB's plain-text HandleList stays a chat-side
// shape and is not ported.
#include "host/TbAddonRoster.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "host/TbAddonChannel.h"
#include "host/TbAddonInfo.h"
#include "host/TbAddonOrders.h"
#include "host/TbAddonRosterPure.h"
#include "host/TbAddonVerbs.h"
#include "host/TbUpdateCheck.h"
#include "host/player/TbPlayerAuthPure.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/HireLifecycle.h"
#include "runtime/policy/provision/ProfessionSnapshotPolicy.h"
#include "TbBotMgr.h"
#include "host/TbHostAltBots.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/run/TbRunHooks.h"
#include "host/TbH3.h"
#include "PlayerbotAIStorage.h"
#include "playerbot/PlayerbotAI.h"

#include "BattlenetAccountMgr.h"
#include "CharacterCache.h"
#include "Config.h"
#include "DB2Stores.h"
#include "Define.h"
#include "GitRevision.h"
#include "Group.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "RBAC.h"
#include "World.h"
#include "WorldSession.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace TortoiseBots
{
namespace roster
{
namespace
{
using ProfessionSnapshotPolicy::IsProfessionSkill;

// The claimed row's professions, TB's `skillId:value` list from the bot's
// known profession skill lines; "-" when it holds none.
std::string ClaimedProfsOf(Player* bot)
{
    if (!bot)
        return "-";
    std::vector<ClaimedProfession> profs;
    for (SkillLineEntry const* skill : sSkillLineStore)
    {
        if (!skill || skill->ParentSkillLineID != 0 ||
            !IsProfessionSkill(std::uint32_t(skill->CategoryID), skill->ID))
            continue;
        if (!bot->HasSkill(skill->ID))
            continue;
        profs.push_back(ClaimedProfession{ skill->ID, bot->GetSkillValue(skill->ID) });
    }
    return ClaimedProfs(profs);
}

// The caller's Battle.net account, read fresh per command like the `.bot`
// entry does: a game account counts as owned only while it is still one of
// the caller's Battle.net account's game accounts now.
struct OwnerScope
{
    std::uint32_t bnet = 0;
    bool Owns(std::uint32_t gameAccount) const
    {
        if (!bnet || !gameAccount)
            return false;
        auto it = memo.find(gameAccount);
        if (it == memo.end())
            it = memo.emplace(gameAccount, Battlenet::AccountMgr::GetIdByGameAccount(gameAccount)).first;
        return it->second == bnet;
    }
private:
    mutable std::unordered_map<std::uint32_t, std::uint32_t> memo;
};

OwnerScope ScopeOf(Player* player)
{
    OwnerScope scope;
    WorldSession* session = player ? player->GetSession() : nullptr;
    if (!session)
        return scope;
    scope.bnet = session->GetBattlenetAccountId();
    if (!scope.Owns(session->GetAccountId()))
        return OwnerScope{};
    return scope;
}

bool HasTbPermission(Player* player)
{
    WorldSession* session = player ? player->GetSession() : nullptr;
    return session && session->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
}

player::BotFacts FactsOf(Player* requester, Player* bot, OwnerScope const& scope)
{
    player::BotFacts facts;
    if (!bot)
        return facts;
    ObjectGuid const guid = bot->GetGUID();
    facts.isBot = BotMgr::Instance().IsBot(guid);
    std::uint32_t const gameAccount = sCharacterCache->GetCharacterAccountIdByGuid(guid);
    if (scope.Owns(gameAccount))
        facts.account = scope.bnet;
    facts.master = BotMgr::Instance().MasterOf(guid).GetCounter();
    facts.commandedByCaller = requester && cmd::IsCommandedBy(requester, bot);
    if (Group* group = bot->GetGroup())
    {
        ObjectGuid const leader = group->GetLeaderGUID();
        facts.groupLeader = leader.GetCounter();
        facts.leaderIsBot = BotMgr::Instance().IsBot(leader);
    }
    facts.inRun = run::BotInRunningRun(bot);
    return facts;
}

std::string ClassName(uint8 classId)
{
    ChrClassesEntry const* entry = sChrClassesStore.LookupEntry(classId);
    if (entry && entry->Name[LOCALE_enUS])
        return entry->Name[LOCALE_enUS];
    return "-";
}

std::string AreaName(uint32 areaId)
{
    char const* name = nullptr;
    if (AreaTableEntry const* area = sAreaTableStore.LookupEntry(areaId))
        name = area->AreaName[LOCALE_enUS];
    return (name && *name) ? name : "";
}

std::string RosterLocation(uint32 mapId, uint32 zoneId, uint32 areaId)
{
    uint32 const displayAreaId = areaId ? areaId : zoneId;
    std::string const name = displayAreaId ? AreaName(displayAreaId) : "";
    if (!name.empty())
        return name;
    if (!mapId && !zoneId && !areaId)
        return "-";
    return "map:" + std::to_string(mapId) + ",zone:" + std::to_string(zoneId) + ",area:" + std::to_string(areaId);
}

// The visible bots, oldest TB-row material first: owned alts and bots in the
// caller's group the caller may command, sorted by name like `.bot who`.
std::vector<Player*> VisibleBots(Player* requester, player::Caller const& caller, OwnerScope const& scope)
{
    std::vector<Player*> bots;
    for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
    {
        Player* bot = ObjectAccessor::FindPlayer(guid);
        if (!bot || !bot->IsInWorld())
            continue;
        if (!RosterVisible(caller, FactsOf(requester, bot, scope)))
            continue;
        bots.push_back(bot);
    }
    std::sort(bots.begin(), bots.end(), [](Player* left, Player* right) { return left->GetName() < right->GetName(); });
    return bots;
}

bool InRequesterGroup(Player* requester, Player* bot)
{
    Group* group = requester ? requester->GetGroup() : nullptr;
    return group && group->IsMember(bot->GetGUID());
}

RosterRow ToRosterRow(Player* bot, bool grouped)
{
    RosterRow row;
    row.guidLow = bot->GetGUID().GetCounter();
    row.name = bot->GetName();
    row.classId = bot->GetClass();
    // The stream holds in-world bots only, so starting is never seen here; a
    // session already asked to log out still reads removing while it runs down.
    row.state = RosterStateOf(true, false, BotMgr::Instance().LogoutRequested(bot->GetGUID()));
    row.grouped = grouped;
    row.location = RosterLocation(bot->GetMapId(), bot->GetZoneId(), bot->GetAreaId());
    row.className = ClassName(bot->GetClass());
    return row;
}

ClaimedRow ToClaimedRow(Player* requester, std::uint32_t guidLow, bool isAlt)
{
    ClaimedRow row;
    row.guidLow = guidLow;
    row.isAlt = isAlt ? 1 : 0;
    ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(guidLow);
    Player* bot = ObjectAccessor::FindPlayer(guid);
    bool const inWorld = bot && bot->IsInWorld();
    if (inWorld)
    {
        row.name = bot->GetName();
        row.classId = bot->GetClass();
        row.level = bot->GetLevel();
        row.grouped = InRequesterGroup(requester, bot);
        row.location = RosterLocation(bot->GetMapId(), bot->GetZoneId(), bot->GetAreaId());
        row.profs = ClaimedProfsOf(bot);
    }
    else if (CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(guid))
    {
        row.name = entry->Name;
        row.classId = entry->Class;
        row.level = entry->Level;
        row.location = "-";
    }
    // TB's gear lock: a level-60 bot's kit is locked to its master's distribution.
    row.gearLocked = row.level >= 60 ? 1 : 0;
    row.state = RosterStateOf(inWorld, BotMgr::Instance().LoginPending(guid),
        BotMgr::Instance().LogoutRequested(guid));
    row.className = ClassName(std::uint8_t(row.classId));
    return row;
}

// The Guild tab: the guild bots the caller controls, then the caller's own alts playing on their own in the caller's guild
// (they take guild orders too).
std::vector<ClaimedRow> ClaimedRows(Player* requester, std::uint32_t callerBnet)
{
    std::vector<ClaimedRow> rows;
    for (std::uint32_t guidLow : ClaimLifecycle::Instance().GetControlledBots(requester))
        rows.push_back(ToClaimedRow(requester, guidLow, false));
    if (!requester->GetGuildId() || !callerBnet)
        return rows;
    for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
    {
        std::uint32_t const guidLow = std::uint32_t(guid.GetCounter());
        if (!tbhost::altbots::IsAutonomous(guid) || tbhost::altbots::OwnerBnetOf(guidLow) != callerBnet)
            continue;
        Player* alt = ObjectAccessor::FindPlayer(guid);
        if (alt && alt->GetGuildId() == requester->GetGuildId())
            rows.push_back(ToClaimedRow(requester, guidLow, true));
    }
    return rows;
}

std::string TransportFor(Player* requester)
{
    // Pre-BG group first, then the current one; a BG group or no group falls back to self-whisper when the channel is on.
    Group* group = requester ? requester->GetOriginalGroup() : nullptr;
    bool const hadOriginal = group != nullptr;
    if (!group)
        group = requester ? requester->GetGroup() : nullptr;
    bool const bg = !hadOriginal && group && group->isBGGroup();
    bool const channelOn = sWorld->getBoolConfig(CONFIG_ADDON_CHANNEL);
    return TransportVerdict(channelOn, group != nullptr, bg);
}

void SendTrailer(Player* requester)
{
    addon::Send(requester, VersionLine(GitRevision::GetFullVersion()));
    addon::Send(requester, ProtoLine());
    addon::Send(requester, LatestLine(updatecheck::LatestModule(), updatecheck::LatestAddon()));
    // Counted like ROSTER: the token list exceeds one 255-byte message, so
    // the channel would truncate a single line mid-token.
    std::vector<std::string> const verbs = addon::AdvertisedVerbs();
    addon::Send(requester, VerbsBegin(verbs.size()));
    for (std::string const& chunk : VerbsChunks(verbs))
        addon::Send(requester, chunk);
    addon::Send(requester, std::string(kVerbsEnd));
    std::vector<std::string> caps = CapsFor(addon::AdvertisedCaps(), HasTbPermission(requester));
    addonorders::AppendDynamicOrderCaps(caps);
    addonverbs::AppendDynamicVerbCaps(caps);
    addon::Send(requester, CapsLine(caps));
    addon::Send(requester, TransportLine(TransportFor(requester)));
}

void HandleRoster(Player* requester, std::string_view /*args*/)
{
    if (!requester)
        return;
    player::Caller caller;
    caller.gm = HasTbPermission(requester);
    caller.account = requester->GetSession() ? requester->GetSession()->GetBattlenetAccountId() : 0;
    caller.guid = requester->GetGUID().GetCounter();
    OwnerScope const scope = ScopeOf(requester);
    caller.account = scope.bnet;

    std::vector<Player*> const bots = VisibleBots(requester, caller, scope);
    // A hire is not a roster row (TortoiseBots parity): its Logout would delete the character, so the
    // addon must not offer the roster's lifecycle buttons for it. It stays a bot target through
    // BOTSTATE below, so the party/bot panels keep working.
    std::vector<Player*> rosterBots;
    rosterBots.reserve(bots.size());
    for (Player* bot : bots)
        if (!HireLifecycle::Instance().IsHired(bot->GetGUID()))
            rosterBots.push_back(bot);
    std::vector<RosterRow> rows;
    rows.reserve(rosterBots.size());
    for (Player* bot : rosterBots)
        rows.push_back(ToRosterRow(bot, InRequesterGroup(requester, bot)));

    addon::Send(requester, RosterBegin(rows.size()));
    for (RosterRow const& row : rows)
        addon::Send(requester, RosterLine(row));
    addon::Send(requester, "TBM:ROSTER_END");

    // A player's alts playing on their own, TB's #872 line: the autonomous rows, comma-joined, empty when none.
    addon::Send(requester, AltBotsLine(tbhost::altbots::Names(caller.account)));

    // The CC stream rides here (TB Info.cpp:501-505); f-info owns the lines.
    addoninfo::AppendCcAssign(requester);

    std::vector<ClaimedRow> const claimed = ClaimedRows(requester, caller.account);
    addon::Send(requester, ClaimedBegin(claimed.size()));
    for (ClaimedRow const& row : claimed)
        addon::Send(requester, ClaimedLine(row));
    addon::Send(requester, "TBM:CLAIMED_END");

    std::vector<BotStateLine> states;
    for (Player* bot : bots)
    {
        if (!InRequesterGroup(requester, bot))
            continue;
        BotStateLine state;
        state.name = bot->GetName();
        state.fields = "move=" + MovementWord(bot, PlayerbotAIStorage::Instance().GetAI(bot));
        states.push_back(state);
    }
    addon::Send(requester, BotStateBegin(states.size()));
    for (BotStateLine const& state : states)
        addon::Send(requester, BotStateText(state));
    addon::Send(requester, "TBM:BOTSTATE_END");

    SendTrailer(requester);
}

void HandleAlts(Player* requester, std::string_view /*args*/)
{
    if (!requester)
        return;
    player::Caller caller;
    caller.gm = HasTbPermission(requester);
    caller.account = requester->GetSession() ? requester->GetSession()->GetBattlenetAccountId() : 0;
    caller.guid = requester->GetGUID().GetCounter();
    OwnerScope const scope = ScopeOf(requester);
    caller.account = scope.bnet;

    // TB's away summary: one progress line per alt playing on its own, over the owner's last-logout window.
    auto const away = tbhost::altbots::AwayLines(caller.account);
    for (auto const& named : away)
    {
        AltSumLine line;
        line.name = named.first;
        line.text = named.second;
        addon::Send(requester, AltSumLineText(line));
    }
    addon::Send(requester, AltSumEnd(away.size()));
}
} // namespace

std::string MovementWord(Player* bot, PlayerbotAI* ai)
{
    MoveState state;
    if (!bot)
        return BotMoveWord(state);
    state.freeBot = BotMgr::Instance().IsFreeBot(bot->GetGUID());
    if (ai)
    {
        state.passive = ai->HasStrategy("passive", BotState::BOT_STATE_NON_COMBAT);
        state.following = ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT);
        state.staying = ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT);
        state.guarding = ai->HasStrategy("guard", BotState::BOT_STATE_NON_COMBAT);
        state.free = ai->HasStrategy("free", BotState::BOT_STATE_NON_COMBAT);
        return BotMoveWord(state);
    }
    // A bot whose engine is not running has no strategies: the last order is
    // the only movement fact left.
    std::string const verb = h3::LastOrder(bot->GetGUID()).verb;
    state.passive = verb == "flee";
    state.staying = verb == "stay" || verb == "come" || verb == "hold" || verb == "comestay";
    state.guarding = verb == "guard";
    state.free = verb == "freemove";
    state.following = !state.freeBot && !state.passive && !state.staying && !state.guarding && !state.free;
    return BotMoveWord(state);
}

void RegisterAddonVerbsRoster()
{
    addon::RegisterVerb("roster", &HandleRoster);
    addon::RegisterVerb("list", &HandleRoster);
    addon::RegisterVerb("alts", &HandleAlts);
}
} // namespace roster
} // namespace TortoiseBots

#else   // no engine: the verbs stay unregistered and the channel answers unsupported

namespace TortoiseBots
{
namespace roster
{
void RegisterAddonVerbsRoster() { }
std::string MovementWord(Player*, PlayerbotAI*) { return {}; }
} // namespace roster
} // namespace TortoiseBots

#endif
