// The Raids tab's observed-raid sampler (forever/src/host/raids/TbObservedRaids.h). The groups, the fight window and the
// ready/debuff rows are the shared Turtle code (runtime/RaidTelemetry.h, runtime/CombatMonitorService.h,
// runtime/BoundFightPolicy.h, runtime/ObservedRaidPolicy.h); this file only reads ForeverCore's world and feeds them.
// Nothing keeps a Player, Unit or Map pointer past the call that read it.
#include "host/raids/TbObservedRaids.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/cmd/TbCmdFeeds.h"
#include "runtime/BoundFightPolicy.h"
#include "runtime/CombatMonitorService.h"
#include "runtime/ObservedRaidPolicy.h"

#include "ai/playerbot/DungeonPlanMgr.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"

#include "Creature.h"
#include "GameTime.h"
#include "Group.h"
#include "GroupMgr.h"
#include "Map.h"
#include "TypeContainerVisitor.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "Player.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace raids
{
namespace
{
namespace CM = ::TortoiseBots::CombatMonitor;
namespace CT = ::TortoiseBots::CommanderTelemetry;
namespace OR = ::TortoiseBots::ObservedRaid;

constexpr uint32 kDetailCadenceMs = 5000;

// The copy a group is sampled on: the set the 2 s collection found, so the sampler never walks the world itself.
struct SelectedCopy
{
    uint32 map = 0;
    uint32 instance = 0;
};

std::map<uint32, SelectedCopy>& RaidSet()
{
    static std::map<uint32, SelectedCopy> set;
    return set;
}

// One group's sampler state: the gone-grace of a group it no longer feeds and the fight's boss unit.
struct SampleState
{
    BoundFight::LeadAway away;
    ObjectGuid boss;
    bool inFight = false;
    uint32 pickAtMs = 0;   // the last boss pick attempt (a fight with no boss sweeps the map at most every 2 s)
};

std::map<uint32, SampleState>& States()
{
    static std::map<uint32, SampleState> states;
    return states;
}

// The sampler's flag as the last tick read it: the tick that sees it off after an on tick closes what it fed.
OR::FlagTurn& SamplerFlag()
{
    static OR::FlagTurn flag;
    return flag;
}

bool UnitQualifies(Player* unit)
{
    if (!unit || !unit->IsInWorld() || unit->InBattleground())
        return false;
    Map* map = unit->FindMap();
    return RaidTelemetry::Qualifies(unit->IsInWorld(), unit->InBattleground(), map && map->IsRaid(),
        map ? map->GetInstanceId() : 0);
}

// The bound sampler's rule: the member or its living pet is in combat.
bool MemberFighting(Player* member)
{
    Pet* pet = member->GetPet();
    return member->IsInCombat() || (pet && pet->IsAlive() && pet->IsInWorld() && pet->IsInCombat());
}

char const* ClassName(uint8 cls)
{
    switch (cls)
    {
    case CLASS_WARRIOR: return "warrior";
    case CLASS_PALADIN: return "paladin";
    case CLASS_HUNTER: return "hunter";
    case CLASS_ROGUE: return "rogue";
    case CLASS_PRIEST: return "priest";
    case CLASS_SHAMAN: return "shaman";
    case CLASS_MAGE: return "mage";
    case CLASS_WARLOCK: return "warlock";
    case CLASS_DRUID: return "druid";
    default: return "unknown";
    }
}

// The standing bindings by group: a group they hold is not the observed feed's (the card's own book feeds its fight).
std::map<uint32, std::string> BoundGroups()
{
    std::map<uint32, std::string> out;
    for (cmd::pure::CardView const& card : cmd::StandingCards())
        if (card.groupId)
            out.emplace(card.groupId, card.commanderName);
    return out;
}

// The ready check and boss debuffs of one group, at most every 5 s: the same reads the bound path does per bot (the
// commands feed's FillRaidBotDetail), keyed by member. A group with no online bot member keeps an empty list.
struct DetailCache
{
    bool read = false;   // no read yet: a group with no detail is still fresh after its first (empty) read
    uint32 atMs = 0;
    std::vector<RaidTelemetry::DetailEntry> entries;
};

std::unordered_map<uint32, DetailCache>& DetailCaches()
{
    static std::unordered_map<uint32, DetailCache> caches;
    return caches;
}

void FillDetail(Group* group, std::vector<RaidTelemetry::DetailEntry>& out)
{
    out.clear();
    if (!group)
        return;
    uint32 const now = GameTime::GetGameTimeMS();
    DetailCache& cache = DetailCaches()[uint32(group->GetGUID().GetCounter())];
    if (cache.read && now - cache.atMs < kDetailCadenceMs)
    {
        out = cache.entries;
        return;
    }
    cache.entries.clear();
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* bot = ObjectAccessor::FindConnectedPlayer(slot.guid);
        // Bot members only: a real player's auras and ready facts are not the tab's data and not read.
        if (!bot || !bot->IsInWorld() || !BotMgr::Instance().IsBot(slot.guid))
            continue;
        RaidTelemetry::DetailEntry entry;
        entry.guid = uint32(slot.guid.GetCounter());
        CT::BotExtra extra;
        cmd::FillRaidBotDetail(bot, extra, now);
        if (extra.hasReady)
        {
            entry.hasReady = true;
            entry.readyBuffs = extra.readyBuffs;
            entry.readyCons = extra.readyCons;
            entry.cdReady = extra.cdReady;
            entry.cdKnown = extra.cdKnown;
            entry.cdLongestS = extra.cdLongestS;
        }
        entry.debuffs = std::move(extra.debuffs);
        entry.mc = extra.mc;
        if (entry.hasReady || !entry.debuffs.empty() || entry.mc)
            cache.entries.push_back(std::move(entry));
    }
    cache.atMs = now;
    cache.read = true;
    out = cache.entries;
}

Group* GroupById(uint32 groupId)
{
    return groupId ? sGroupMgr->GetGroupByGUID(ObjectGuid::Create<HighGuid::Party>(groupId)) : nullptr;
}

bool IsBossUnit(uint32 mapId, Creature* creature)
{
    if (!creature)
        return false;
    if (ai::DungeonPlanSnapshot()->IsBossEntry(mapId, creature->GetEntry()))
        return true;
    CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(creature->GetEntry());
    return info && (info->flags_extra & (CREATURE_FLAG_EXTRA_DUNGEON_BOSS | CREATURE_FLAG_EXTRA_INSTANCE_BIND));
}

// The engaged units the book names by low guid, resolved through one pass of the map's object store.
struct EngagedCreatures
{
    std::set<uint32> const& counters;
    std::unordered_map<uint32, Creature*>& out;

    template <class T>
    void Visit(std::unordered_map<ObjectGuid, T*> const& objects)
    {
        if constexpr (std::is_base_of_v<Creature, T>)
            for (auto const& entry : objects)
                if (counters.count(uint32(entry.first.GetCounter())))
                    out.emplace(uint32(entry.first.GetCounter()), entry.second);
    }
};

// The fight's boss among the engaged units: the boss-flagged one with the most health (BoundFight::PickBoss). The book
// keeps a unit's low guid, so the engaged rows are resolved through one pass of the map's object store, at most every 2 s
// while a fight has no boss.
void PickBoss(uint32 groupId, Player* anchor, SampleState& state, uint32 nowMs)
{
    if (!anchor || nowMs - state.pickAtMs < 2000)
        return;
    state.pickAtMs = nowMs;
    Map* map = anchor->FindMap();
    if (!map)
        return;
    std::vector<CM::EngagedUnit> const engaged = CombatMonitorService::Instance().EngagedNow(groupId);
    if (engaged.empty())
        return;

    std::set<uint32> counters;
    for (CM::EngagedUnit const& unit : engaged)
        counters.insert(uint32(unit.guid));
    std::unordered_map<uint32, Creature*> found;
    EngagedCreatures find{ counters, found };
    TypeContainerVisitor<EngagedCreatures, MapStoredObjectTypesContainer> visitor(find);
    visitor.Visit(map->GetObjectsStore());

    std::vector<BoundFight::BossCandidate> candidates;
    std::vector<ObjectGuid> guids;
    for (CM::EngagedUnit const& unit : engaged)
    {
        auto const it = found.find(uint32(unit.guid));
        Creature* creature = it == found.end() ? nullptr : it->second;
        if (!creature || !creature->IsInWorld() || !IsBossUnit(creature->GetMapId(), creature))
            continue;
        BoundFight::BossCandidate candidate;
        candidate.entry = creature->GetEntry();
        candidate.guid = unit.guid;
        candidate.name = creature->GetName();
        candidate.maxHealth = uint32(creature->GetMaxHealth());
        candidate.boss = true;
        candidates.push_back(std::move(candidate));
        guids.push_back(creature->GetGUID());
    }
    int const picked = BoundFight::PickBoss(candidates);
    if (picked < 0)
        return;
    CombatMonitorService::Instance().NoteBoss(groupId, candidates[size_t(picked)].entry,
        candidates[size_t(picked)].name.c_str(), candidates[size_t(picked)].guid);
    state.boss = guids[size_t(picked)];
}

// The boss's state for the fight's outcome: an evade is a fight that ended with him alive and home.
void SampleBossState(uint32 groupId, Player* anchor, SampleState const& state)
{
    if (state.boss.IsEmpty() || !anchor)
        return;
    Unit* boss = ObjectAccessor::GetUnit(*anchor, state.boss);
    if (!boss)
        return;
    Creature* creature = boss->ToCreature();
    bool atHome = false;
    if (creature)
    {
        Position const home = creature->GetRespawnPosition();
        atHome = boss->GetDistance2d(home.GetPositionX(), home.GetPositionY()) <= CM::kBossHomeYd;
    }
    CombatMonitorService::Instance().NoteBossState(groupId, boss->IsAlive(), boss->IsInCombat(),
        creature && creature->IsInEvadeMode(), boss->IsAlive() && boss->GetHealth() >= boss->GetMaxHealth(), atHome);
}

// One group's 1 Hz sample: only the members standing on the copy the collection selected feed the book, so a member in
// another instance, on another map or outdoors never opens, extends or keeps the group's fight.
void SampleGroup(uint32 groupId, SelectedCopy const& copy, SampleState& state)
{
    Group* group = GroupById(groupId);
    if (!group)
        return;

    std::vector<CM::MemberInfo> members;
    std::vector<Player*> onCopy;
    bool anyInCombat = false;
    size_t alive = 0;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindConnectedPlayer(slot.guid);
        if (!member || !member->IsInWorld())
            continue;
        Map* map = member->FindMap();
        if (!map || !OR::OnSelectedCopy(copy.map, copy.instance, member->GetMapId(), map->GetInstanceId()))
            continue;
        onCopy.push_back(member);
        CM::MemberInfo info;
        info.guid = uint32(slot.guid.GetCounter());
        info.name = member->GetName();
        info.cls = ClassName(member->GetClass());
        info.role = PlayerbotAI::IsTank(member) ? CM::Role::Tank
            : PlayerbotAI::IsHeal(member) ? CM::Role::Healer : CM::Role::Damage;
        info.subgroup = int(group->GetMemberGroup(slot.guid));
        members.push_back(std::move(info));
        anyInCombat = anyInCombat || MemberFighting(member);
        if (member->IsAlive())
            ++alive;
    }
    bool anyBotOnCopy = false;
    for (Player* member : onCopy)
        anyBotOnCopy = anyBotOnCopy || BotMgr::Instance().IsBot(member->GetGUID());
    // A copy holding only humans is no run: the group's bots left it since the collection.
    if (!OR::SampleHoldsBot(copy.instance, anyBotOnCopy))
        return;

    CM::FightContext ctx;
    ctx.kind = "raid";
    uint32 const now = GameTime::GetGameTimeMS();
    CombatMonitorService::Instance().NoteBinding(groupId, "raid#" + std::to_string(groupId), 0, copy.map);
    CombatMonitorService::Instance().Refresh(groupId, std::move(members), anyInCombat,
        !onCopy.empty() && alive == 0, ctx, {}, now);

    if (!CombatMonitorService::Instance().InFight(groupId) || onCopy.empty())
    {
        state.boss = ObjectGuid();
        state.inFight = false;
        state.pickAtMs = 0;
        return;
    }
    if (!state.inFight)
    {
        state.boss = ObjectGuid();
        state.inFight = true;
        state.pickAtMs = 0;
    }
    Player* anchor = onCopy.front();
    if (state.boss.IsEmpty())
        PickBoss(groupId, anchor, state, now);
    SampleBossState(groupId, anchor, state);
}

void Sample()
{
    std::set<uint32> bound;
    for (auto const& entry : BoundGroups())
        bound.insert(entry.first);
    uint32 const now = GameTime::GetGameTimeMS();

    std::set<uint32> groups;
    for (auto const& entry : RaidSet())
        groups.insert(entry.first);
    for (auto const& entry : States())
        groups.insert(entry.first);

    for (uint32 const groupId : groups)
    {
        auto stateIt = States().find(groupId);
        if (stateIt == States().end())
            stateIt = States().emplace(groupId, SampleState()).first;
        SampleState& state = stateIt->second;

        // A group a binding took over: the card's own book feeds its fight, so this one is closed and dropped rather
        // than left open until the grace.
        if (bound.count(groupId))
        {
            CombatMonitorService::Instance().CloseUnfinished(groupId, now);
            CombatMonitorService::Instance().Forget(groupId);
            States().erase(stateIt);
            RaidSet().erase(groupId);
            continue;
        }

        auto copyIt = RaidSet().find(groupId);
        bool const observed = copyIt != RaidSet().end();
        Group* group = observed ? GroupById(groupId) : nullptr;
        bool const usable = group != nullptr;
        if (state.away.Overdue(usable, now))
        {
            CombatMonitorService::Instance().CloseUnfinished(groupId, now);
            CombatMonitorService::Instance().Forget(groupId);
            States().erase(stateIt);
            RaidSet().erase(groupId);
            continue;
        }
        if (!usable)
            continue;
        SampleGroup(groupId, copyIt->second, state);
    }
}
} // namespace

bool RaidsOn()
{
    return sPlayerbotAIConfig.observabilityRaids;
}

bool RaidsDetailOn()
{
    return RaidsOn() && sPlayerbotAIConfig.observabilityRaidsDetail;
}

void Collect(std::vector<Player*> const& bots, std::vector<RaidTelemetry::GroupInfo>& out)
{
    out.clear();
    std::map<uint32, std::string> const bound = BoundGroups();
    bool const raidsOn = RaidsOn();
    bool const detailOn = RaidsDetailOn();

    // The cycle's own list is already in hand: a raid group holding one of these bots is a row.
    std::set<uint32> candidates;
    for (Player* bot : bots)
    {
        if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported())
            continue;
        if (Group* group = bot->GetGroup(); group && group->isRaidGroup())
            candidates.insert(uint32(group->GetGUID().GetCounter()));
    }

    std::map<uint32, SelectedCopy> nextSet;
    std::set<uint32> rows;
    for (uint32 const groupId : candidates)
    {
        Group* group = GroupById(groupId);
        if (!group)
            continue;

        ObjectGuid const leaderGuid = group->GetLeaderGUID();
        Player* leader = ObjectAccessor::FindConnectedPlayer(leaderGuid);

        // The copy is a qualifying bot's: the leader's when the leader is one, else the first qualifying bot's
        // (ObservedRaid::SelectCopy). A group outside a raid copy keeps its leader's place, so its roster row stays.
        std::vector<OR::CopyMember> facts;
        facts.reserve(group->GetMemberSlots().size());
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
        {
            Player* member = ObjectAccessor::FindConnectedPlayer(slot.guid);
            if (!member || !member->IsInWorld())
                continue;
            OR::CopyMember fact;
            fact.leader = slot.guid == leaderGuid;
            fact.bot = BotMgr::Instance().IsBot(slot.guid);
            fact.qualifies = UnitQualifies(member);
            fact.map = member->GetMapId();
            fact.instance = fact.qualifies && member->FindMap() ? member->FindMap()->GetInstanceId() : 0;
            facts.push_back(fact);
        }
        OR::CopyChoice const copy = OR::SelectCopy(facts);
        uint32 map = 0, instance = 0;
        if (copy.found)
        {
            map = copy.map;
            instance = copy.instance;
        }
        else if (leader)
        {
            map = leader->GetMapId();
            instance = leader->GetInstanceId();
        }

        RaidTelemetry::GroupInfo info;
        info.groupId = groupId;
        info.map = map;
        info.instance = instance;
        info.raidGroup = group->isRaidGroup();
        info.leaderGuid = uint32(leaderGuid.GetCounter());
        info.leader = group->GetLeaderName() ? group->GetLeaderName() : "";
        info.commander = bound.find(groupId) != bound.end() ? bound.at(groupId) : std::string();
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
        {
            RaidTelemetry::MemberRef member;
            member.guid = uint32(slot.guid.GetCounter());
            member.sub = int(slot.group);
            Player* online = ObjectAccessor::FindConnectedPlayer(slot.guid);
            member.online = online && online->IsInWorld();
            if (!member.online)
                member.name = slot.name;
            info.members.push_back(std::move(member));
        }
        if (info.leader.empty())
            for (Group::MemberSlot const& slot : group->GetMemberSlots())
                if (slot.guid == leaderGuid && !slot.name.empty())
                    info.leader = slot.name;
        // A bound group's window is the commander card's; only an unbound one carries it here.
        if (info.commander.empty() && raidsOn)
            if (CombatMonitorService::Instance().Enabled() && CombatMonitorService::Instance().InFight(groupId))
                info.combatJson = CombatMonitorService::Instance().WindowJson(groupId);
        if (detailOn)
            FillDetail(group, info.detail);
        out.push_back(std::move(info));
        rows.insert(groupId);
        if (raidsOn && copy.found && info.commander.empty())
            nextSet[groupId] = SelectedCopy{ copy.map, copy.instance };
    }

    std::sort(out.begin(), out.end(), [](RaidTelemetry::GroupInfo const& a, RaidTelemetry::GroupInfo const& b)
    {
        if (a.map != b.map)
            return a.map < b.map;
        if (a.instance != b.instance)
            return a.instance < b.instance;
        return a.groupId < b.groupId;
    });
    RaidSet().swap(nextSet);

    // The detail cache follows the collected set: a group that disbanded or left the raid maps would otherwise keep
    // its entry for the process life.
    for (auto cache = DetailCaches().begin(); cache != DetailCaches().end();)
        cache = rows.count(cache->first) ? std::next(cache) : DetailCaches().erase(cache);
}

void Update(uint32 diff)
{
    bool const on = RaidsOn() && CombatMonitorService::Instance().Enabled();
    if (SamplerFlag().TurnedOff(on))
    {
        // `.reload config` turned the key off under the sampler: close every book it fed at the current time, then
        // forget it, so no window stays open on the tab and the next on turn starts from an empty set.
        uint32 const now = GameTime::GetGameTimeMS();
        std::set<uint32> bound;
        for (auto const& entry : BoundGroups())
            bound.insert(entry.first);
        std::vector<uint32> collected, away;
        for (auto const& entry : RaidSet())
            collected.push_back(entry.first);
        for (auto const& entry : States())
            if (!RaidSet().count(entry.first))
                away.push_back(entry.first);
        std::vector<uint32> const held = OR::HeldGroups(collected, away,
            [&bound](uint32 groupId) { return bound.count(groupId) != 0; });
        OR::ReleaseBooks(held, now,
            [](uint32 groupId, uint32 atMs) { CombatMonitorService::Instance().CloseUnfinished(groupId, atMs); },
            [](uint32 groupId) { CombatMonitorService::Instance().Forget(groupId); });
        RaidSet().clear();
        States().clear();
    }
    if (!on)
        return;

    static uint32 s_sampleMs = 0;
    s_sampleMs += diff;
    if (s_sampleMs < BoundFight::kSampleMs)
        return;
    s_sampleMs = 0;
    Sample();
}

} // namespace raids
} // namespace TortoiseBots

#else

namespace TortoiseBots
{
namespace raids
{
void Collect(std::vector<Player*> const&, std::vector<RaidTelemetry::GroupInfo>& out)
{
    out.clear();
}
void Update(uint32) {}
bool RaidsOn() { return false; }
bool RaidsDetailOn() { return false; }
}
}

#endif
