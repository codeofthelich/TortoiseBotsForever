#include "host/TbCoreGlue.h"
#include "host/TbBackpackSlots.h"
#include "host/TbHostDowntime.h"

#include "TbBotMgr.h"
#include "host/TbH3.h"
#include "host/TbH4.h"
#include "host/TbHostAltBots.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostTown.h"
#include "host/TbUnitHelpers.h"
#include "runtime/HireLifecycle.h"

#include "Bag.h"
#include "CellImpl.h"
#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "CreatureData.h"
#include "DB2Stores.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "Trainer.h"
#include "WorldSession.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <ctime>
#include <limits>
#include <list>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tbhost
{
namespace downtime
{
namespace
{

constexpr uint32_t kTrainer = 1;
constexpr uint32_t kVendor = 2;
constexpr uint32_t kRepair = 4;

constexpr uint32_t kMaxCandidates = 3;      // destination spawns probed per arming
constexpr float kSearchRadiusYd = 20.0f;    // one grid search per arm, once this close to the spawn point

struct Spawn
{
    uint32_t entry = 0;
    uint32_t kinds = 0;
    uint32_t classMask = 0;
    uint32_t faction = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Window
{
    ObjectGuid master;
    uint32_t ownerBnet = 0;
    time_t startedAt = 0;
    Errand current = Errand::None;
    std::vector<Errand> tried;
    uint32_t mapId = 0;         // the map the armed leg was picked on
    uint32_t entry = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    // Where the window opened: the spot a give-up puts the bot back on.
    uint32_t startMapId = 0;
    float startX = 0.0f;
    float startY = 0.0f;
    float startZ = 0.0f;
    float startO = 0.0f;
    ObjectGuid target;
    bool searched = false;
    time_t visitDeadline = 0;
    uint32_t sinceTickMs = 0;
};

std::unordered_map<ObjectGuid, Window>& Windows()
{
    static std::unordered_map<ObjectGuid, Window> windows;
    return windows;
}

// The end of a window that refused to teleport the bot to its owner for a passing reason (either side in
// combat): the bot stays where it stopped and the run's tick keeps the hand-off alive until it lands.
struct Handoff
{
    ObjectGuid master;
    uint32_t ownerBnet = 0;
    std::string note;
    time_t deadline = 0;
    time_t tryAt = 0;
    // A teleport to the owner has started; it is a hand-back only once the core has landed the bot on the
    // map and instance the owner stood in.
    bool awaiting = false;
    uint32_t expectedMapId = 0;
    uint32_t expectedInstanceId = 0;
    uint32_t lostLandings = 0;
};

std::unordered_map<ObjectGuid, Handoff>& Handoffs()
{
    static std::unordered_map<ObjectGuid, Handoff> handoffs;
    return handoffs;
}

// Where a recall that started must land to count: the owner's map and instance at the time of the teleport.
// Map 0 (Eastern Kingdoms) is a map like any other, so a set flag, never an id, says a watch is armed.
struct ArrivalWatch
{
    bool started = false;
    uint32_t mapId = 0;
    uint32_t instanceId = 0;
};

// mapId -> every NPC spawn that can serve an errand. Built once; read on the world thread only.
std::unordered_map<uint32_t, std::vector<Spawn>>& Index()
{
    static std::unordered_map<uint32_t, std::vector<Spawn>> index;
    return index;
}

std::atomic<bool> g_enabled{ false };
std::atomic<float> g_maxDistanceYd{ static_cast<float>(kDefaultMaxDistanceYd) };
std::atomic<uint32_t> g_maxSeconds{ kDefaultMaxMinutes * 60 };

uint32_t KindBit(Errand errand)
{
    switch (errand)
    {
        case Errand::Trainer: return kTrainer;
        case Errand::Vendor: return kVendor;
        case Errand::Repair: return kRepair;
        default: return 0;
    }
}

uint32_t NpcFlagFor(Errand errand)
{
    switch (errand)
    {
        case Errand::Trainer: return UNIT_NPC_FLAG_TRAINER;
        case Errand::Vendor: return UNIT_NPC_FLAG_VENDOR;
        case Errand::Repair: return UNIT_NPC_FLAG_REPAIR;
        default: return 0;
    }
}

template <typename Fn>
void ForEachBagItem(Player* bot, Fn&& fn)
{
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
    {
        if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            fn(item);
    }
    for (uint8_t bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
    {
        Bag* bag = bot->GetBagByPos(bagSlot);
        if (!bag)
            continue;
        for (uint32_t slot = 0; slot < bag->GetBagSize(); ++slot)
        {
            if (Item* item = bag->GetItemByPos(slot))
                fn(item);
        }
    }
}

// The bag walk never yields an equipped piece, so the pure predicate's `equipped` is always false here.
bool IsJunkItem(Player* bot, Item* item)
{
    ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
    if (!proto)
        return false;
    if (!IsJunk(proto->GetQuality(), proto->GetSellPrice(), item->IsSoulBound(), false))
        return false;
    return !tbhost::guild_orders::IsItemReservedForOrder(bot, proto->GetId());
}

bool HasJunk(Player* bot)
{
    bool found = false;
    ForEachBagItem(bot, [&found, bot](Item* item)
    {
        if (!found && IsJunkItem(bot, item))
            found = true;
    });
    return found;
}

// A class trainer's spells are the only source of the training need; the destination walk is separate,
// so a trainer beyond the distance cap still counts as a need and the refusal says "nothing in range".
bool TrainerNeeded(Player* bot)
{
    auto const it = Index().find(bot->GetMapId());
    if (it == Index().end())
        return false;

    uint32_t const classMask = bot->GetClassMask();
    std::vector<uint32_t> checked;
    for (Spawn const& spawn : it->second)
    {
        if (!(spawn.kinds & kTrainer) || !spawn.classMask || !(spawn.classMask & classMask))
            continue;
        uint32_t const trainerId = sObjectMgr->GetCreatureDefaultTrainer(spawn.entry);
        if (!trainerId || std::find(checked.begin(), checked.end(), trainerId) != checked.end())
            continue;
        checked.push_back(trainerId);

        Trainer::Trainer const* trainer = sObjectMgr->GetTrainer(trainerId);
        if (!trainer)
            continue;
        for (Trainer::Spell const& spell : trainer->GetSpells())
        {
            town::TrainerSpellView view;
            view.spellId = spell.SpellId;
            view.moneyCost = spell.MoneyCost;
            view.reqSkillLine = spell.ReqSkillLine;
            view.reqSkillRank = spell.ReqSkillRank;
            view.reqAbility = spell.ReqAbility;
            view.reqLevel = spell.ReqLevel;
            // The errand executes through CanTeachTrainerSpell, which drops a remembered refusal; the need must agree
            // or it walks the bot back to the same trainer for a row the visit will not try.
            if (town::TrainerSpellRefusalRemembered(bot, spawn.entry, spell.SpellId))
                continue;
            if (town::CanTeachTrainerSpellFor(bot, view, 1.0f))
                return true;
        }
    }
    return false;
}

bool RepairNeeded(Player* bot)
{
    return town::CalcInventoryDurabilityPct(bot) < 100 && bot->GetMoney() > 0;
}

bool HostileSpawn(Player* bot, Spawn const& spawn)
{
    FactionTemplateEntry const* npc = sFactionTemplateStore.LookupEntry(spawn.faction);
    FactionTemplateEntry const* self = bot->GetFactionTemplateEntry();
    return npc && self && npc->IsHostileTo(self);
}

// The nearest spawn of that kind within the cap. The first kMaxCandidates by straight-line distance are
// collected, then probed in order (faction not hostile to the bot); the first that passes is the arm.
bool FindDestination(Player* bot, Errand errand, Spawn& out)
{
    auto const it = Index().find(bot->GetMapId());
    if (it == Index().end())
        return false;

    uint32_t const kind = KindBit(errand);
    uint32_t const classMask = bot->GetClassMask();
    float const maxDist = g_maxDistanceYd.load(std::memory_order_relaxed);
    float const px = bot->GetPositionX();
    float const py = bot->GetPositionY();
    float const pz = bot->GetPositionZ();

    std::array<Spawn const*, kMaxCandidates> nearest{};
    std::array<float, kMaxCandidates> nearestDist{};
    uint32_t found = 0;

    for (Spawn const& spawn : it->second)
    {
        if (!(spawn.kinds & kind))
            continue;
        if (errand == Errand::Trainer && (!spawn.classMask || !(spawn.classMask & classMask)))
            continue;
        float const dx = spawn.x - px;
        float const dy = spawn.y - py;
        float const dz = spawn.z - pz;
        float const dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > maxDist)
            continue;

        uint32_t pos = found;
        while (pos > 0 && nearestDist[pos - 1] > dist)
        {
            if (pos < kMaxCandidates)
            {
                nearest[pos] = nearest[pos - 1];
                nearestDist[pos] = nearestDist[pos - 1];
            }
            --pos;
        }
        if (pos < kMaxCandidates)
        {
            nearest[pos] = &spawn;
            nearestDist[pos] = dist;
            if (found < kMaxCandidates)
                ++found;
        }
    }

    for (uint32_t i = 0; i < found; ++i)
    {
        if (HostileSpawn(bot, *nearest[i]))
            continue;
        out = *nearest[i];
        return true;
    }
    return false;
}

// Arms the next needed, untried and reachable errand. False when none is left.
bool ArmNextErrand(Player* bot, Window& window)
{
    for (int guard = 0; guard < 3; ++guard)
    {
        Errand const next = NextErrand(window.tried, TrainerNeeded(bot), HasJunk(bot), RepairNeeded(bot));
        if (next == Errand::None)
            return false;

        Spawn dest;
        if (!FindDestination(bot, next, dest))
        {
            window.tried.push_back(next);
            continue;
        }

        window.current = next;
        window.mapId = bot->GetMapId();
        window.entry = dest.entry;
        window.x = dest.x;
        window.y = dest.y;
        window.z = dest.z;
        window.target = ObjectGuid::Empty;
        window.searched = false;
        // The whole leg (the walk included) is budgeted: a blocked road must not hold the window to its cap.
        window.visitDeadline = time(nullptr) + kVisitSeconds;
        return true;
    }
    return false;
}

Creature* FindTargetCreature(Player* bot, uint32_t entry, ObjectGuid& out)
{
    std::list<Creature*> creatures;
    Trinity::AllCreaturesOfEntryInRange check(bot, entry, kSearchRadiusYd);
    Trinity::CreatureListSearcher<Trinity::AllCreaturesOfEntryInRange> searcher(bot, creatures, check);
    Cell::VisitGridObjects(bot, searcher, kSearchRadiusYd);

    Creature* best = nullptr;
    float bestDist = kSearchRadiusYd + 1.0f;
    for (Creature* creature : creatures)
    {
        if (!creature || !creature->IsAlive() || creature->GetMap() != bot->FindMap())
            continue;
        if (!creature->InSamePhase(bot) || bot->IsHostileTo(creature))
            continue;
        float const dist = bot->GetDistance(creature);
        if (dist <= kSearchRadiusYd && dist < bestDist)
        {
            bestDist = dist;
            best = creature;
        }
    }
    if (best)
        out = best->GetGUID();
    return best;
}

uint32_t DoTrainer(Player* bot, Creature* trainer)
{
    if (!trainer || !town::IsTrainer(trainer) || town::GetTrainerKind(trainer) != town::TrainerKind::Class)
        return 0;
    if (!town::IsTrainerOf(trainer, bot))
        return 0;

    float const discount = bot->GetReputationPriceDiscount(trainer);
    std::vector<town::TrainerSpellView> const spells = town::GetTrainerSpells(trainer);
    uint32_t learned = 0;
    // A freshly learned rank can unlock the next one, so pass again until nothing more is affordable.
    for (uint32_t pass = 0; pass < 20; ++pass)
    {
        bool taught = false;
        for (town::TrainerSpellView const& spell : spells)
        {
            if (!town::CanTeachTrainerSpell(bot, trainer, spell, discount))
                continue;
            if (town::TeachTrainerSpell(bot, trainer, spell.spellId))
            {
                ++learned;
                taught = true;
            }
        }
        if (!taught)
            break;
    }
    return learned;
}

uint32_t DoVendor(Player* bot, Creature* vendor)
{
    if (!vendor || !town::HasVendorStock(vendor))
        return 0;

    // The guids are taken first: every sale moves the remaining items between bag slots.
    std::vector<std::pair<ObjectGuid, uint32_t>> junk;
    ForEachBagItem(bot, [&junk, bot](Item* item)
    {
        if (IsJunkItem(bot, item))
            junk.emplace_back(item->GetGUID(), item->GetCount());
    });

    uint32_t sold = 0;
    for (auto const& [guid, count] : junk)
    {
        Item* item = bot->GetItemByGuid(guid);
        if (item && town::SellItem(bot, vendor, item, count))
            ++sold;
    }
    return sold;
}

uint32_t DoRepair(Player* bot, Creature* vendor)
{
    if (!vendor)
        return 0;
    return town::RepairAll(bot, vendor, bot->GetReputationPriceDiscount(vendor));
}

void TellMaster(Window const& window, std::string const& text)
{
    Player* master = window.master.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(window.master);
    if (master && master->GetSession())
        ChatHandler(master->GetSession()).SendSysMessage("TortoiseBots: " + text);
}

void TellOwner(ObjectGuid const& owner, std::string const& text)
{
    Player* master = owner.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(owner);
    if (master && master->GetSession())
        ChatHandler(master->GetSession()).SendSysMessage("TortoiseBots: " + text);
}

// The window owns the bot's feet while it is open, but `StopMoving` only stops the spline: a follow, chase
// or point generator left behind starts the bot again, so it is cleared and the bot idles.
void StandDown(Player* bot)
{
    bot->StopMoving();
    MotionMaster* motion = bot->GetMotionMaster();
    if (motion && motion->GetCurrentMovementGeneratorType() != IDLE_MOTION_TYPE)
    {
        motion->Clear();
        motion->MoveIdle();
    }
}

// One point move per leg. `isMoving()` alone is not the question: a leftover generator (a fight's chase, the
// engine's follow while combat paused the window) keeps it true and the walk to the NPC never starts.
void WalkTo(Player* bot, float x, float y, float z)
{
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() != POINT_MOTION_TYPE)
        bot->GetMotionMaster()->MovePoint(0, x, y, z);
}

void FinishLeg(Player* bot, Window& window)
{
    StandDown(bot);
    if (window.current != Errand::None)
        window.tried.push_back(window.current);
    window.current = Errand::None;
    window.target = ObjectGuid::Empty;
    window.searched = false;
    window.visitDeadline = 0;
}

// At the target: interact with the required NPC flag, run the leg in one pass, tell the master, close it.
void RunLeg(Player* bot, Window& window, Creature* npc)
{
    Errand const errand = window.current;
    StandDown(bot);

    uint32_t count = 0;
    if (town::NpcIfCanInteract(bot, npc->GetGUID(), NpcFlagFor(errand)))
    {
        switch (errand)
        {
            case Errand::Trainer: count = DoTrainer(bot, npc); break;
            case Errand::Vendor: count = DoVendor(bot, npc); break;
            case Errand::Repair: count = std::min<uint32_t>(DoRepair(bot, npc), 1); break;
            default: break;
        }
    }

    std::string const line = LegLine(errand, bot->GetName(), count);
    if (!line.empty())
        TellMaster(window, line);
    TC_LOG_INFO("tortoisebots", "[W6] downtime-leg bot={} errand={} npc={} count={}",
        bot->GetName(), ErrandName(errand), npc->GetEntry(), count);
    FinishLeg(bot, window);
}

void AdvanceWindow(Player* bot, Window& window)
{
    if (window.current == Errand::None)
    {
        if (!ArmNextErrand(bot, window))
        {
            End(bot, kNoteFinished, false);
            return;
        }
    }

    if (VisitExpired(window.visitDeadline, time(nullptr)))
    {
        TC_LOG_DEBUG("tortoisebots", "[W6] downtime-visit-timeout bot={} errand={}",
            bot->GetName(), ErrandName(window.current));
        FinishLeg(bot, window);
        return;
    }

    Creature* target = window.target.IsEmpty() ? nullptr : ObjectAccessor::GetCreature(*bot, window.target);
    if (target && (!target->IsInWorld() || !target->IsAlive() || target->GetMap() != bot->FindMap()))
        target = nullptr;

    if (!target && !window.searched)
    {
        // One search per arm, once the bot is close to the spawn point.
        if (bot->GetDistance(window.x, window.y, window.z) > kSearchRadiusYd)
        {
            WalkTo(bot, window.x, window.y, window.z);
            return;
        }

        window.searched = true;
        target = FindTargetCreature(bot, window.entry, window.target);
        if (!target)
        {
            TC_LOG_DEBUG("tortoisebots", "[W6] downtime-no-npc bot={} errand={} entry={}",
                bot->GetName(), ErrandName(window.current), window.entry);
            FinishLeg(bot, window);
            return;
        }
    }

    if (!target)
    {
        // The NPC the search found left the world or died: stop waiting for the visit cap.
        if (!window.target.IsEmpty())
            FinishLeg(bot, window);
        return;
    }

    if (bot->GetDistance(target) <= INTERACTION_DISTANCE)
    {
        RunLeg(bot, window, target);
        return;
    }
    WalkTo(bot, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ());
}

// What an end's hand-back managed. `Handoff` is a refusal with a passing cause: the bot stays where it
// stopped and the hand-off map retries; `Failed` is one the core will not clear, and the owner hears it.
enum class RecallStatus : uint8_t
{
    None = 0,
    Started,
    Handoff,
    Failed
};

std::string RecallReason(TortoiseBots::h3::Rec const& rec)
{
    for (auto const& [key, value] : rec.Pairs())
        if (key == "code")
            return value;
    return "teleport-refused";
}

// The window's end hands the bot back. A give-up puts it on the spot the errand started from; an owner
// that is no longer in the bot's place (another map, or an instance the bot never entered) gets the bot
// teleported beside it, which is the only way in: the engine's catch-up never enters an instance.
// `arrival` says where a teleport that started must land, so the caller can keep the hand-back until then.
RecallStatus RecallBot(Player* bot, Window const& window, char const* note, std::string& reason,
    ArrivalWatch& arrival)
{
    arrival = ArrivalWatch();
    Player* owner = window.master.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(window.master);
    bool const ownerReal = owner && owner->GetSession() && HasNetworkTransportCompat(owner->GetSession());
    // A battleground is not a place a bot may be dropped into: an owner there gets no recall.
    bool const ownerHere = ownerReal && owner->IsInWorld() && owner != bot && !owner->InBattleground();
    // An owner on a loading screen has left its old map but not entered the new one yet, so there is no place
    // to compare: the hand-back waits for it to land instead of being written off as an end with nowhere to go.
    bool const ownerLoading = ownerReal && owner != bot && !owner->InBattleground() && !owner->IsInWorld();
    bool const gaveUp = std::string_view(note) == kNoteGaveUp;
    float const fromStart = window.startMapId == bot->GetMapId()
        ? bot->GetExactDist(window.startX, window.startY, window.startZ)
        : std::numeric_limits<float>::max();
    if (!bot->IsAlive() || bot->InBattleground())
        return RecallStatus::None;
    if (ownerLoading)
    {
        TC_LOG_INFO("tortoisebots", "[W6] downtime-recall-wait bot={} owner-loading", bot->GetName());
        return RecallStatus::Handoff;
    }
    Recall const plan = PlanRecall(gaveUp, ownerHere,
        bot->GetMapId(), bot->GetInstanceId(),
        ownerHere ? owner->GetMapId() : 0, ownerHere ? owner->GetInstanceId() : 0,
        fromStart, kRecallDistanceYd);
    if (plan == Recall::None)
        return RecallStatus::None;

    if (plan == Recall::Owner)
    {
        TortoiseBots::h3::Rec rec("downtime-recall");
        if (TortoiseBots::h4::TeleportBotNextTo(bot, owner, false, rec))
        {
            arrival.started = true;
            arrival.mapId = owner->GetMapId();
            arrival.instanceId = owner->GetInstanceId();
            TC_LOG_INFO("tortoisebots", "[W6] downtime-recall bot={} to=owner map={} instance={}",
                bot->GetName(), arrival.mapId, arrival.instanceId);
            return RecallStatus::Started;
        }
        reason = RecallReason(rec);
        TC_LOG_INFO("tortoisebots", "[W6] downtime-recall-refused bot={} to=owner reason={}", bot->GetName(), reason);
        return TransientRecallRefusal(reason) ? RecallStatus::Handoff : RecallStatus::Failed;
    }

    if (bot->IsBeingTeleported() || bot->IsInFlight())
        return RecallStatus::None;   // the walk home resumes with the engine; this is only the shortcut

    if (!bot->TeleportTo(WorldLocation(window.startMapId, window.startX, window.startY, window.startZ, window.startO)))
    {
        // The owner is beside the bot here: the engine's own walk home is the fallback, nothing to report.
        TC_LOG_INFO("tortoisebots", "[W6] downtime-recall-refused bot={} to=start map={}", bot->GetName(), window.startMapId);
        return RecallStatus::None;
    }
    TC_LOG_INFO("tortoisebots", "[W6] downtime-recall bot={} to=start map={}", bot->GetName(), window.startMapId);
    return RecallStatus::Started;
}

void StartHandoff(Player* bot, Window const& window, char const* note, ArrivalWatch const* arrival = nullptr)
{
    time_t const now = time(nullptr);
    Handoff& handoff = Handoffs()[bot->GetGUID()];
    handoff.master = window.master;
    handoff.ownerBnet = window.ownerBnet;
    handoff.note = note;
    handoff.deadline = now + kHandoffSeconds;
    handoff.tryAt = now + kHandoffRetrySeconds;
    // A recall that already started is watched until the core lands the bot where the owner stood.
    handoff.awaiting = arrival && arrival->started;
    handoff.expectedMapId = arrival ? arrival->mapId : 0;
    handoff.expectedInstanceId = arrival ? arrival->instanceId : 0;
    handoff.lostLandings = 0;
    TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff bot={} retry-in={}s bound={}s awaiting={}",
        bot->GetName(), kHandoffRetrySeconds, kHandoffSeconds, handoff.awaiting);
}

// Runs from the owned bot's world tick: both characters are read again, then the one teleport path is tried
// again. The bot waits where it stopped, since walking cannot enter its owner's instance. A teleport that
// started is only a hand-back once the core has landed the bot: the worldport acknowledgement checks
// admission again and ports it home when the instance refuses it (Map.cpp: CannotEnter at the ack).
void RetryHandoff(Player* bot)
{
    auto it = Handoffs().find(bot->GetGUID());
    if (it == Handoffs().end())
        return;
    Handoff& handoff = it->second;
    time_t const now = time(nullptr);

    if (handoff.awaiting)
    {
        Arrival const arrival = HandoffArrival(bot->IsBeingTeleported(), bot->GetMapId(),
            bot->GetInstanceId(), handoff.expectedMapId, handoff.expectedInstanceId);
        if (arrival == Arrival::InTransit)
            return;
        handoff.awaiting = false;
        if (arrival == Arrival::Lost)
        {
            ++handoff.lostLandings;
            TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-lost bot={} landed={}/{} wanted={}/{} try={}",
                bot->GetName(), bot->GetMapId(), bot->GetInstanceId(),
                handoff.expectedMapId, handoff.expectedInstanceId, handoff.lostLandings);
            if (!HandoffRetryAllowed(handoff.lostLandings))
            {
                TellOwner(handoff.master, HandoffRefusedLine(bot->GetName()));
                Handoffs().erase(it);
                return;
            }
            handoff.tryAt = now + kHandoffRetrySeconds;
            return;
        }
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-landed bot={} map={} instance={}",
            bot->GetName(), bot->GetMapId(), bot->GetInstanceId());
        handoff.tryAt = now;   // landed where the owner stood; the owner check below settles it
    }

    if (now < handoff.tryAt)
        return;

    Player* owner = handoff.master.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(handoff.master);
    HandoffOwner const state = OwnerHandoffState(
        owner && owner->GetSession() && HasNetworkTransportCompat(owner->GetSession()),
        owner && owner->IsInWorld(), owner && owner->IsBeingTeleported(),
        owner && owner->InBattleground());
    if (state == HandoffOwner::Gone || state == HandoffOwner::Battleground)
    {
        // A logout is the only silent drop (the hand-back has nobody left to reach); a battleground has no
        // place for a bot.
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-drop bot={} reason={}", bot->GetName(),
            state == HandoffOwner::Gone ? "owner-gone" : "battleground");
        Handoffs().erase(it);
        return;
    }
    if (state == HandoffOwner::Loading)
    {
        // The owner is on a portal's loading screen (out of the world until the acknowledgement): keep the
        // hand-back and go once it lands, bounded so a stuck screen cannot hold the bot forever.
        if (HandoffExpired(handoff.deadline, now))
        {
            TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-failed bot={} bound passed loading", bot->GetName());
            TellOwner(handoff.master, HandoffFailedLine(bot->GetName(), handoff.note));
            Handoffs().erase(it);
            return;
        }
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-wait bot={} reason=owner-loading", bot->GetName());
        handoff.tryAt = now + kHandoffRetrySeconds;
        return;
    }
    if (bot->InBattleground())
    {
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-drop bot={} reason=battleground", bot->GetName());
        Handoffs().erase(it);
        return;
    }
    if (SamePlace(bot->GetMapId(), bot->GetInstanceId(), owner->GetMapId(), owner->GetInstanceId()))
    {
        // It walked back, the catch-up put it down or the owner left the instance: nothing left to hand over.
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-done bot={} with=owner", bot->GetName());
        Handoffs().erase(it);
        return;
    }
    if (HandoffExpired(handoff.deadline, now))
    {
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-failed bot={} bound passed", bot->GetName());
        TellOwner(handoff.master, HandoffFailedLine(bot->GetName(), handoff.note));
        Handoffs().erase(it);
        return;
    }
    // A dead bot is left to its own corpse run (no revive here); it can still be handed over once it lives.
    if (bot->IsAlive())
    {
        TortoiseBots::h3::Rec rec("downtime-handoff");
        if (TortoiseBots::h4::TeleportBotNextTo(bot, owner, false, rec))
        {
            TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-start bot={} to=owner map={} instance={}",
                bot->GetName(), owner->GetMapId(), owner->GetInstanceId());
            // Kept until the landing is confirmed; a started teleport is not an arrival.
            handoff.awaiting = true;
            handoff.expectedMapId = owner->GetMapId();
            handoff.expectedInstanceId = owner->GetInstanceId();
            return;
        }
        std::string const reason = RecallReason(rec);
        if (!TransientRecallRefusal(reason))
        {
            TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-failed bot={} reason={}", bot->GetName(), reason);
            TellOwner(handoff.master, HandoffFailedLine(bot->GetName(), handoff.note));
            Handoffs().erase(it);
            return;
        }
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-wait bot={} reason={}", bot->GetName(), reason);
    }
    handoff.tryAt = now + kHandoffRetrySeconds;
}

} // namespace

void LoadConfig()
{
    g_enabled.store(sConfigMgr->GetBoolDefault("TortoiseBots.World.Downtime", false), std::memory_order_relaxed);
    float const distance = sConfigMgr->GetFloatDefault("TortoiseBots.World.Downtime.MaxDistance",
        static_cast<float>(kDefaultMaxDistanceYd));
    g_maxDistanceYd.store(std::clamp(distance, static_cast<float>(kMinMaxDistanceYd),
        static_cast<float>(kMaxMaxDistanceYd)), std::memory_order_relaxed);
    int32_t const minutes = sConfigMgr->GetIntDefault("TortoiseBots.World.Downtime.MaxMinutes", kDefaultMaxMinutes);
    g_maxSeconds.store(uint32_t(std::clamp<int32_t>(minutes, kMinMaxMinutes, kMaxMaxMinutes)) * 60,
        std::memory_order_relaxed);
}

bool Enabled()
{
    return g_enabled.load(std::memory_order_relaxed);
}

void BuildIndex()
{
    auto& index = Index();
    index.clear();

    std::unordered_map<uint32_t, bool> vendorStock;
    uint32_t spawns = 0;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        (void)spawnId;
        CreatureTemplate const* tmpl = sObjectMgr->GetCreatureTemplate(data.id);
        if (!tmpl)
            continue;

        uint64_t const npcflag = data.npcflag.value_or(tmpl->npcflag);
        uint32_t kinds = 0;
        uint32_t classMask = 0;

        if (npcflag & UNIT_NPC_FLAG_TRAINER)
        {
            uint32_t const trainerId = sObjectMgr->GetCreatureDefaultTrainer(data.id);
            Trainer::Trainer const* trainer = trainerId ? sObjectMgr->GetTrainer(trainerId) : nullptr;
            // ForeverCore's class trainers are Type::None (Trainer.h) with one class's mask.
            if (trainer && trainer->GetType() == Trainer::Type::None)
            {
                uint32_t const mask = trainer->GetClassMask();
                if (mask && (mask & (mask - 1)) == 0)
                {
                    kinds |= kTrainer;
                    classMask = mask;
                }
            }
        }
        if (npcflag & UNIT_NPC_FLAG_VENDOR)
        {
            auto [it, inserted] = vendorStock.try_emplace(data.id, false);
            if (inserted)
            {
                VendorItemData const* list = sObjectMgr->GetNpcVendorItemList(data.id);
                it->second = list && !list->Empty();
            }
            if (it->second)
                kinds |= kVendor;
        }
        if (npcflag & UNIT_NPC_FLAG_REPAIR)
            kinds |= kRepair;
        if (!kinds)
            continue;

        MapEntry const* map = sMapStore.LookupEntry(data.mapId);
        if (!map || map->Instanceable())
            continue;

        Spawn spawn;
        spawn.entry = data.id;
        spawn.kinds = kinds;
        spawn.classMask = classMask;
        spawn.faction = tmpl->faction;
        spawn.x = data.spawnPoint.GetPositionX();
        spawn.y = data.spawnPoint.GetPositionY();
        spawn.z = data.spawnPoint.GetPositionZ();
        index[data.mapId].push_back(spawn);
        ++spawns;
    }

    TC_LOG_INFO("server.loading", "TortoiseBots: downtime errand index: {} NPC spawns on {} maps", spawns, index.size());
}

std::string Start(Player* bot, Player* master, bool& ok, Refusal* refusal)
{
    ok = false;
    if (refusal)
        *refusal = Refusal::None;

    auto refuse = [&](Refusal reason)
    {
        if (refusal)
            *refusal = reason;
        return RefusalText(reason, bot ? bot->GetName() : std::string());
    };

    if (!Enabled())
        return refuse(Refusal::Disabled);
    if (!bot || !master || !bot->IsInWorld() || !bot->GetSession())
        return refuse(Refusal::NoBot);

    ObjectGuid const guid = bot->GetGUID();
    auto const& manager = TortoiseBots::BotMgr::Instance();
    bool const owned = manager.IsOwnedBot(guid);
    bool const pool = manager.IsPoolBot(guid);
    bool const hired = TortoiseBots::HireLifecycle::Instance().IsHired(guid);
    bool const autonomous = altbots::IsAutonomous(guid);
    WorldSession* masterSession = master->GetSession();
    uint32_t const ownerBnet = masterSession ? masterSession->GetBattlenetAccountId() : 0;
    bool const sameOwner = ownerBnet != 0 && ownerBnet == manager.AddingOwnerBnetOf(guid);
    bool const together = master->IsInWorld() &&
        SamePlace(bot->GetMapId(), bot->GetInstanceId(), master->GetMapId(), master->GetInstanceId());

    StartRefusal const gate = CheckStart(bot->IsAlive(), owned && sameOwner, hired, pool, autonomous, together);
    if (gate == StartRefusal::Dead)
        return refuse(Refusal::Dead);
    if (gate == StartRefusal::NotOwnedAlt)
        return refuse(Refusal::NotOwnedAlt);
    if (gate == StartRefusal::Autonomous)
        return refuse(Refusal::Autonomous);
    if (gate == StartRefusal::NotTogether)
        return refuse(Refusal::NotTogether);
    if (Windows().find(guid) != Windows().end())
        return refuse(Refusal::AlreadyOut);

    bool const anyNeed = TrainerNeeded(bot) || HasJunk(bot) || RepairNeeded(bot);
    if (!anyNeed)
        return refuse(Refusal::NothingNeeded);

    Window window;
    window.master = master->GetGUID();
    window.ownerBnet = ownerBnet;
    window.startedAt = time(nullptr);
    window.startMapId = bot->GetMapId();
    window.startX = bot->GetPositionX();
    window.startY = bot->GetPositionY();
    window.startZ = bot->GetPositionZ();
    window.startO = bot->GetOrientation();
    if (!ArmNextErrand(bot, window))
        return refuse(Refusal::NothingInRange);

    std::string errands = ErrandName(window.current);
    std::vector<Errand> preview = window.tried;
    preview.push_back(window.current);
    for (;;)
    {
        Errand const next = NextErrand(preview, TrainerNeeded(bot), HasJunk(bot), RepairNeeded(bot));
        if (next == Errand::None)
            break;
        preview.push_back(next);
        errands += ", ";
        errands += ErrandName(next);
    }

    Windows()[guid] = window;
    // A start needs the owner with the bot, so an outstanding hand-off is already satisfied.
    Handoffs().erase(guid);
    StandDown(bot);
    TC_LOG_INFO("tortoisebots", "[W6] downtime-start bot={} master={} errands={}",
        bot->GetName(), master->GetName(), errands);
    ok = true;
    return StartLine(bot->GetName(), errands);
}

void Tick(Player* bot, uint32_t diffMs)
{
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
        return;

    RetryHandoff(bot);

    auto it = Windows().find(bot->GetGUID());
    if (it == Windows().end())
        return;

    Window& window = it->second;
    window.sinceTickMs += diffMs;
    if (window.sinceTickMs < kTickMs)
        return;
    window.sinceTickMs = 0;

    if (!Enabled())
    {
        End(bot, kNoteHadToBreakOff, false);
        return;
    }

    Player* master = window.master.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(window.master);
    bool const masterReal = master && HasNetworkTransportCompat(master->GetSession());
    // The core removes a player from its old map before the portal's acknowledgement, so an owner on a
    // dungeon loading screen is out of the world for its whole length. That is a hand-back to wait for, not
    // a logout: only a lost session ends the window silently.
    bool const masterGone = !masterReal;
    bool const masterLoading = masterReal && !master->IsInWorld();
    bool const out = !bot->IsAlive() || bot->InBattleground();
    bool const expired = WindowExpired(window.startedAt, time(nullptr), g_maxSeconds.load(std::memory_order_relaxed));
    if (masterGone || out || expired)
    {
        End(bot, expired ? kNoteGaveUp : kNoteHadToBreakOff, masterGone);
        return;
    }
    if (masterLoading)
    {
        // The errand is over (its owner left the map) but the bot may not be stranded: the end starts a
        // bounded hand-back that waits for the owner to land and then runs.
        End(bot, kNoteHadToBreakOff, true);
        return;
    }

    if (bot->IsInCombat())
        return;

    // An errand never crosses maps: the arm's coordinates belong to the map it was picked on, and map 0
    // (Eastern Kingdoms) is a map like any other. The owner leaving the bot's map or instance ends it too:
    // the end's recall is what puts the bot back with its owner.
    if (ArmStranded(window.mapId, bot->GetMapId()) ||
        !SamePlace(bot->GetMapId(), bot->GetInstanceId(), master->GetMapId(), master->GetInstanceId()))
    {
        End(bot, kNoteHadToBreakOff, false);
        return;
    }

    AdvanceWindow(bot, window);
}

bool IsActive(ObjectGuid const& bot)
{
    return Windows().find(bot) != Windows().end();
}

void End(Player* bot, char const* note, bool silent, HandBack handBack)
{
    if (!bot)
        return;
    auto const it = Windows().find(bot->GetGUID());
    if (it == Windows().end())
        return;

    Window const window = it->second;
    Windows().erase(it);

    if (bot->IsInWorld())
    {
        StandDown(bot);
        std::string reason;
        ArrivalWatch arrival;
        RecallStatus const recall = RecallBot(bot, window, note, reason, arrival);
        // The hand-back: a refusal with a passing cause is retried until the owner lands and the bot is there,
        // but only when the run itself ended. An accepted order runs the bot where it stands, so it gets the
        // one recall try and no retry that the order would drop.
        if (recall == RecallStatus::Started && arrival.started)
            StartHandoff(bot, window, note, &arrival);
        else if (recall == RecallStatus::Handoff && handBack == HandBack::ToOwner)
            StartHandoff(bot, window, note);
        if (!silent)
        {
            if (handBack == HandBack::ToOrder)
            {
                if (recall == RecallStatus::Started)
                    TellMaster(window, EndLine(bot->GetName(), note));
                else if (recall == RecallStatus::None)
                    TellMaster(window, OrderEndLine(bot->GetName(), note));
                else
                    TellOwner(window.master, HandoffFailedLine(bot->GetName(), note));
            }
            else if (recall == RecallStatus::Failed)
                TellOwner(window.master, HandoffFailedLine(bot->GetName(), note));
            else if (recall == RecallStatus::Handoff)
                TellOwner(window.master, HandoffWaitingLine(bot->GetName(), note));
            else
                TellMaster(window, EndLine(bot->GetName(), note));
        }
    }
    TC_LOG_INFO("tortoisebots", "[W6] downtime-end bot={} note={}", bot->GetName(), note);
}

void CancelHandoff(ObjectGuid const& bot)
{
    if (Handoffs().erase(bot))
        TC_LOG_INFO("tortoisebots", "[W6] downtime-handoff-cancel bot-guid={}", bot.ToString());
}

void OnBotLogout(ObjectGuid const& bot)
{
    Windows().erase(bot);
    Handoffs().erase(bot);
}

void OnOwnerLogout(uint32_t ownerBnet)
{
    if (!ownerBnet)
        return;
    auto& windows = Windows();
    for (auto it = windows.begin(); it != windows.end();)
    {
        if (it->second.ownerBnet == ownerBnet)
            it = windows.erase(it);
        else
            ++it;
    }
    auto& handoffs = Handoffs();
    for (auto it = handoffs.begin(); it != handoffs.end();)
    {
        if (it->second.ownerBnet == ownerBnet)
            it = handoffs.erase(it);
        else
            ++it;
    }
}

} // namespace downtime
} // namespace tbhost
