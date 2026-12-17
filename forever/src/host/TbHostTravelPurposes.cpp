#include "host/TbCoreGlue.h"
#include "host/TbAutoProfs.h"
#include "host/TbAutoToolsPure.h"
#include "host/TbHostAltBots.h"
#include "host/TbHostAuction.h"
#include "host/TbHostCapitalErrands.h"
#include "host/TbHostTown.h"
#include "host/TbHostTravelPurposes.h"
#include "host/TbMountShop.h"
#include "host/TbTownHelpers.h"
#include "host/travel/TbClassTrainerSearch.h"
#include "host/travel/TbGatherNodeSearch.h"
#include "host/travel/TbGatherTripPlan.h"
#include "host/travel/TbSpawnAreaKeys.h"
#include "host/travel/TbTrainerTripPlan.h"
#include "host/travel/TbTravelCore.h"
#include "host/TbHostGuildOrderFarmPure.h"

#include "runtime/HireLifecycle.h"
#include "runtime/policy/ah/AhBuyerPolicy.h"
#include "TbBotMgr.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/policy/rpg/LocalPickPolicy.h"
#include "playerbot/policy/travel/MountShopPolicy.h"
#include "playerbot/policy/travel/TravelErrandPolicy.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/actions/ChooseTravelTargetAction.h"
#include "playerbot/strategy/values/MaintenanceValues.h"
#include "playerbot/strategy/values/TravelValues.h"
#include "playerbot/strategy/values/TrainerValues.h"
#include "playerbot/policy/town/TownErrandPolicy.h"

#include "Config.h"
#include "CreatureData.h"
#include "GameObject.h"
#include "GameObjectData.h"
#include "GridDefines.h"
#include "Guild.h"
#include "GuildMgr.h"
#include "Log.h"
#include "Map.h"
#include "GameTime.h"
#include "Pools/PoolMgr.h"
#include "DB2Stores.h"
#include "ObjectMgr.h"
#include "PhasingHandler.h"
#include "Player.h"
#include "TerrainMgr.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Trainer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <ctime>
#include <map>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

// The prelude's sLog is its printf proxy, which TC_LOG_*'s `Log* logInstance = sLog;` cannot take; put the core's
// logger back for this file's own lines (as TbHostAhBot.cpp).
#undef sLog
#define sLog Log::instance()

namespace tbhost
{
namespace travel
{

namespace
{

constexpr uint32_t kTrainerPurpose = 1u << 7;
static_assert(kTrainerPurpose == uint32_t(ai::TravelDestinationPurpose::Trainer), "TravelValues.h: Trainer purpose bit");
static_assert(kGatherMiningPurpose == uint32_t(ai::TravelDestinationPurpose::GatherMining), "TravelValues.h: GatherMining bit");
static_assert(kGatherHerbalismPurpose == uint32_t(ai::TravelDestinationPurpose::GatherHerbalism),
    "TravelValues.h: GatherHerbalism bit");
static_assert(kSkillMining == uint32_t(SKILL_MINING) && kSkillHerbalism == uint32_t(SKILL_HERBALISM), "SharedDefines: node skills");

// The host gathers on arrival only with this key on (TbBotMgr reads the same key for the free gather tick).
// The herb and ore trips' own key (decision on #473 after #641): TortoiseBots.World.GatherTrips, default on since #1261 proved the trips live. A trip also
// needs gathering itself on (TortoiseBots.World.Professions, #641's sweep gathers the node on arrival). With the trip key
// off nothing of the trips runs: no node index, no boot area scan, no need answer and no log line.
bool GatherTripsOn()
{
    return sConfigMgr->GetBoolDefault("TortoiseBots.World.GatherTrips", true) &&
        sConfigMgr->GetBoolDefault("TortoiseBots.World.Professions", true);
}

// The keys as they were when the node index was built (GameObjectPurposes, once at boot). Latched on first use, which is
// the boot-time purpose map build.
bool GatherIndexOn()
{
    static bool const on = GatherTripsOn();
    return on;
}

// The gather need's background probe, one slot per bot and purpose (review of 4eba29dd5, medium 1): each request is
// tagged with where and in which session it was asked, and its result is used only while ResultUsable holds. The reaper
// drops slots nobody asked for (SlotReapable); a logout forgets the bot's slots at once (ForgetGatherProbes); a search
// still running then is kept as an orphan until it ends, and shutdown waits for all of them (DrainGatherProbes).
long long SteadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct GatherProbeOrigin
{
    uint32_t map = 0;
    uint32_t instance = 0;
    uintptr_t session = 0;   // the WorldSession the bot was asked in: a relog is another session
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct GatherProbeSlot
{
    std::future<GatherSearchResult> pending;
    GatherProbeOrigin origin;
    long long requestedMs = 0;
    long long answeredMs = 0;    // 0: no answer yet
    long long retryAfterMs = 0;  // steady ms: no new search before this (after a result that could not be used)
    long long touchedMs = 0;     // the last ask, for the reaper
    bool answer = false;
    ai::PartitionedTravelList candidates;   // the collected result the answer was built from (the chooser takes it)
    std::string lastNeedLog;                // the need's last logged state (NoteGatherNeed)
    // Spawns the pick refused at its route or navmesh gate (NoteGatherSpawnUnreachable), kept while RefusalsStillHold.
    std::vector<ai::WorldPosition const*> refused;
    GatherProbeOrigin refusedOrigin;
    long long refusedSinceMs = 0;
};

std::mutex& GatherProbeLock()
{
    static std::mutex lock;
    return lock;
}

std::map<std::pair<uint64_t, uint32_t>, GatherProbeSlot>& GatherProbeSlots()
{
    static std::map<std::pair<uint64_t, uint32_t>, GatherProbeSlot> slots;
    return slots;
}

std::vector<std::future<GatherSearchResult>>& GatherProbeOrphans()
{
    static std::vector<std::future<GatherSearchResult>> orphans;
    return orphans;
}

std::atomic<uint32_t>& GatherProbesInFlight()
{
    static std::atomic<uint32_t> count{ 0 };
    return count;
}

// Under GatherProbeLock: the shared collection window (TbGatherTripPlan.h TakeCollectSlot).
CollectWindow& GatherCollectWindow()
{
    static CollectWindow window;
    return window;
}

// Under GatherProbeLock: the shared window for area reads on the bot's thread (kGatherAreaFillsPerWindow).
CollectWindow& GatherAreaFillWindow()
{
    static CollectWindow window;
    return window;
}

// The kept area keys of gather spawns (TbSpawnAreaKeys.h): read by workers, written on bots' update threads.
std::shared_mutex& SpawnAreaLock()
{
    static std::shared_mutex lock;
    return lock;
}

std::unordered_map<ai::WorldPosition const*, uint16_t>& SpawnAreaKeys()
{
    static std::unordered_map<ai::WorldPosition const*, uint16_t> keys;
    return keys;
}

// The bot is on a selected trip of this gather purpose (ready, travelling or working): the chooser picked it, so its
// continuing condition asks for eligibility, not for the probe's origin (TbGatherTripPlan.h GatherNeedAnswer).
bool OnSelectedGatherTrip(PlayerbotAI* ai, uint32_t purpose)
{
    ai::AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    ai::Value<ai::TravelTarget*>* value = context ? context->GetValue<ai::TravelTarget*>("travel target") : nullptr;
    ai::TravelTarget* target = value ? value->Get() : nullptr;
    ai::TravelDestination* destination = target ? target->GetDestination() : nullptr;
    if (!destination || uint32_t(destination->GetPurpose()) != purpose)
        return false;
    ai::TravelStatus const status = target->GetStatus();
    return status == ai::TravelStatus::TRAVEL_STATUS_READY || status == ai::TravelStatus::TRAVEL_STATUS_TRAVEL ||
        status == ai::TravelStatus::TRAVEL_STATUS_WORK;
}

bool FutureDone(std::future<GatherSearchResult> const& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

GatherProbeOrigin OriginOf(Player const* bot)
{
    GatherProbeOrigin o;
    o.map = bot->GetMapId();
    o.instance = bot->GetInstanceId();
    o.session = reinterpret_cast<uintptr_t>(bot->GetSession());
    o.x = bot->GetPositionX();
    o.y = bot->GetPositionY();
    o.z = bot->GetPositionZ();
    return o;
}

bool OriginStillHolds(Player const* bot, GatherProbeOrigin const& o, long long requestedMs, long long nowMs)
{
    return ResultUsable(bot->GetMapId() == o.map, bot->GetInstanceId() == o.instance,
        reinterpret_cast<uintptr_t>(bot->GetSession()) == o.session, bot->GetExactDist(o.x, o.y, o.z), nowMs - requestedMs);
}

bool RefusalsHold(Player const* bot, GatherProbeOrigin const& o, long long sinceMs, long long nowMs)
{
    return RefusalsStillHold(bot->GetMapId() == o.map, bot->GetInstanceId() == o.instance,
        reinterpret_cast<uintptr_t>(bot->GetSession()) == o.session, bot->GetExactDist(o.x, o.y, o.z), nowMs - sinceMs);
}

// Under GatherProbeLock. At most once per kGatherSweepEveryMs: drop slots nobody asked for, and orphans that ended.
void SweepGatherProbes(long long nowMs)
{
    static long long lastSweepMs = 0;
    if (lastSweepMs && nowMs - lastSweepMs < kGatherSweepEveryMs)
        return;
    lastSweepMs = nowMs;
    auto& slots = GatherProbeSlots();
    for (auto it = slots.begin(); it != slots.end();)
    {
        bool const pending = it->second.pending.valid();
        if (SlotReapable(pending, pending && FutureDone(it->second.pending), nowMs - it->second.touchedMs))
            it = slots.erase(it);   // a done future does not wait in its destructor
        else
            ++it;
    }
    auto& orphans = GatherProbeOrphans();
    orphans.erase(std::remove_if(orphans.begin(), orphans.end(),
        [](std::future<GatherSearchResult> const& f) { return !f.valid() || FutureDone(f); }), orphans.end());
}

// Every creature entry with the trainer npc flag and a class trainer (Trainer::Type::None, the type IsTrainerOf reads with
// the class mask) of its own, read once from ObjectMgr: entry -> trainer id.
std::map<uint32_t, uint32_t> const& ClassTrainerEntries()
{
    static std::map<uint32_t, uint32_t> const entries = []()
    {
        std::map<uint32_t, uint32_t> out;
        for (auto const& [entry, info] : ObjectMgr::instance()->GetCreatureTemplates())
        {
            if (!(info.npcflag & UNIT_NPC_FLAG_TRAINER))
                continue;
            uint32_t const trainerId = ObjectMgr::instance()->GetCreatureDefaultTrainer(entry);
            Trainer::Trainer const* trainer = trainerId ? ObjectMgr::instance()->GetTrainer(trainerId) : nullptr;
            if (trainer && trainer->GetType() == Trainer::Type::None)
                out.emplace(entry, trainerId);
        }
        return out;
    }();
    return entries;
}

// The spells of each class's own skill lines (SkillLine category SKILL_CATEGORY_CLASS, the class in its race/class info,
// the SkillLineAbility row's class mask), read once from the DB2 stores: index = class id. The same lines `.tb train`'s
// class pass and the spell chains read (host/TbSpellChains.cpp). Riding, professions and weapon skills are other
// categories, so their trainer rows never count.
std::set<uint32_t> const& ClassLineSpells(uint8_t classId)
{
    static std::vector<std::set<uint32_t>> const byClass = []()
    {
        std::vector<std::set<uint32_t>> out(MAX_CLASSES);
        for (SkillLineEntry const* line : sSkillLineStore)
        {
            if (!line || line->CategoryID != SKILL_CATEGORY_CLASS)
                continue;
            uint32_t lineClasses = 0;
            for (SkillRaceClassInfoEntry const* info : sDB2Manager.GetSkillRaceClassInfo(line->ID))
                lineClasses |= uint32_t(info->ClassMask);
            std::vector<SkillLineAbilityEntry const*> const* abilities = sDB2Manager.GetSkillLineAbilitiesBySkill(line->ID);
            if (!abilities)
                continue;
            for (uint32_t classId = 1; classId < MAX_CLASSES; ++classId)
            {
                uint32_t const classBit = 1u << (classId - 1);
                if (!(lineClasses & classBit))
                    continue;
                for (SkillLineAbilityEntry const* row : *abilities)
                    if (row->Spell > 0 && (!row->ClassMask || (uint32_t(row->ClassMask) & classBit)))
                        out[classId].insert(uint32_t(row->Spell));
            }
        }
        return out;
    }();
    static std::set<uint32_t> const none;
    return classId < byClass.size() ? byClass[classId] : none;
}

// The spell a trainer row gives: the row's spell itself, or for a learn-spell row the spell its effect teaches.
uint32_t TaughtSpell(uint32_t rowSpellId)
{
    if (SpellInfo const* si = sSpellMgr->GetSpellInfo(rowSpellId, DIFFICULTY_NONE))
        for (SpellEffectInfo const& effect : si->GetEffects())
            if (effect.Effect == SPELL_EFFECT_LEARN_SPELL && effect.TriggerSpell)
                return effect.TriggerSpell;
    return rowSpellId;
}

// One trainer row that teaches a spell of the class's own skill lines, with what the per-bot check needs. Static data.
struct ClassRow
{
    uint32_t entry = 0;
    uint32_t spellId = 0;
    uint32_t taught = 0;
    uint32_t cost = 0;
    uint32_t faction = 0;
    uint8_t reqLevel = 0;
    uint32_t reqSkillLine = 0;
    uint32_t reqSkillRank = 0;
    std::array<uint32_t, 3> reqAbility = {};
    TrainerSpell view;                   // the row in the shape the trainer values and the action read
};

struct ClassTable
{
    std::vector<ClassRow> rows;          // own-class-line rows of every trainer (npc flag + Trainer::Type::None, class mask)
    std::vector<uint32_t> relevantSpells;
    std::vector<uint32_t> requiredSkills; // the distinct ReqSkillLine values of those rows (the cache key reads them)
};

// Built once, for every class: the walk over every trainer and row, the class-line test and the learn-spell lookup are
// paid here and never again per bot (review of 1da79fe7b: the per-tick scan of every trainer row, riding and profession
// trainers included, with a spell lookup per row).
ClassTable const& ClassRows(uint8_t classId)
{
    static std::vector<ClassTable> const byClass = []()
    {
        std::vector<ClassTable> out(MAX_CLASSES);
        for (uint32_t classId = 1; classId < MAX_CLASSES; ++classId)
        {
            std::set<uint32_t> const& classSpells = ClassLineSpells(uint8_t(classId));
            if (classSpells.empty())
                continue;
            uint32_t const classBit = 1u << (classId - 1);
            std::set<uint32_t> skills;
            std::set<uint32_t> relevant;
            for (auto const& [entry, trainerId] : ClassTrainerEntries())
            {
                Trainer::Trainer const* trainer = ObjectMgr::instance()->GetTrainer(trainerId);
                if (!trainer || !(trainer->GetClassMask() & classBit))
                    continue;
                for (Trainer::Spell const& spell : trainer->GetSpells())
                {
                    uint32_t const taught = TaughtSpell(spell.SpellId);
                    if (!classSpells.count(spell.SpellId) && !classSpells.count(taught))
                        continue;   // riding, profession and weapon rows: not this class's lines
                    ClassRow row;
                    row.entry = entry;
                    row.spellId = spell.SpellId;
                    row.taught = taught;
                    row.cost = spell.MoneyCost;
                    if (CreatureTemplate const* tmpl = ObjectMgr::instance()->GetCreatureTemplate(entry))
                        row.faction = tmpl->faction;
                    relevant.insert(row.spellId);
                    relevant.insert(row.taught);
                    row.reqLevel = spell.ReqLevel;
                    row.reqSkillLine = spell.ReqSkillLine;
                    row.reqSkillRank = spell.ReqSkillRank;
                    for (std::size_t i = 0; i < row.reqAbility.size() && i < spell.ReqAbility.size(); ++i)
                    {
                        row.reqAbility[i] = spell.ReqAbility[i];
                        if (row.reqAbility[i])
                            relevant.insert(row.reqAbility[i]);
                    }
                    row.view.spell = row.spellId;
                    row.view.spellCost = row.cost;
                    row.view.reqSkill = row.reqSkillLine;
                    row.view.reqSkillValue = row.reqSkillRank;
                    row.view.reqLevel = row.reqLevel;
                    if (row.reqSkillLine)
                        skills.insert(row.reqSkillLine);
                    out[classId].rows.push_back(row);
                }
            }
            out[classId].relevantSpells.assign(relevant.begin(), relevant.end());
            out[classId].requiredSkills.assign(skills.begin(), skills.end());
        }
        return out;
    }();
    static ClassTable const none;
    return classId < byClass.size() ? byClass[classId] : none;
}

// One own-class row as the pure rule reads it (TbTrainerTripPlan.h): its price and whether the bot can learn it now (the
// same checks as town::CanTeachTrainerSpell, the price left out). ownClassLine holds by construction of ClassRows.
TrainerRowFacts ReadRow(Player const* bot, ClassRow const& spell)
{
    TrainerRowFacts row;
    row.cost = TrainerTripPrice(spell.cost,
        bot->GetReputationPriceDiscount(sFactionTemplateStore.LookupEntry(spell.faction)));
    row.ownClassLine = true;
    bool prereqsOk = !spell.reqSkillLine || bot->GetSkillValue(spell.reqSkillLine) >= spell.reqSkillRank;
    for (uint32_t req : spell.reqAbility)
        if (req && !bot->HasSpell(req))
            prereqsOk = false;
    bool const known = town::TrainerRowAlreadyKnown(bot, spell.spellId) ||
        town::TrainerSpellRefusalRemembered(bot, spell.entry, spell.spellId);
    row.learnableNow = ai::TrainerRankDueAndAffordable(known, bot->GetLevel(), spell.reqLevel,
        bot->IsSpellFitByClassAndRace(spell.spellId), prereqsOk, spell.cost, 0.0f, 0);
    return row;
}

TrainerStateKey KeyOf(Player const* bot, ClassTable const& table)
{
    TrainerStateKey key;
    key.level = bot->GetLevel();
    key.knownSpells = TrainerSpellKnowledge(table.relevantSpells,
        [bot](uint32_t id) { return bot->HasSpell(id); });
    for (uint32_t skill : table.requiredSkills)
        key.requiredSkills = key.requiredSkills * 1000003u + bot->GetSkillValue(skill);
    key.requiredSkills = key.requiredSkills * 1000003u + town::TrainerRefusalRevision();
    return key;
}

// The learnable own-class rows of one bot, cached on TrainerStateKey (level, known spells, the required skills): the
// Turtle side kept the same answer behind TrainerStateSignature. A fully trained bot, the common steady state, pays one
// key read per ask. Bot AI can run on map update threads, so the table is behind a mutex.
struct BotLearnable
{
    TrainerStateKey key;
    std::vector<ClassRow const*> rows;
};

std::mutex& CacheLock()
{
    static std::mutex lock;
    return lock;
}

std::unordered_map<uint64_t, BotLearnable>& Cache()
{
    static std::unordered_map<uint64_t, BotLearnable> cache;
    return cache;
}

std::vector<ClassRow const*> LearnableRows(Player const* bot)
{
    if (!bot)
        return {};
    ClassTable const& table = ClassRows(bot->GetClass());
    if (table.rows.empty())
        return {};
    TrainerStateKey const now = KeyOf(bot, table);
    std::lock_guard<std::mutex> guard(CacheLock());
    auto found = Cache().find(bot->GetGUID().GetCounter());
    bool const cached = found != Cache().end();
    if (!TrainerStateStale(cached, cached ? found->second.key : TrainerStateKey(), now))
        return found->second.rows;
    BotLearnable fresh;
    fresh.key = now;
    for (ClassRow const& row : table.rows)
        if (RowCountsForClassTrip(ReadRow(bot, row)))
            fresh.rows.push_back(&row);
    std::vector<ClassRow const*> rows = fresh.rows;
    Cache()[bot->GetGUID().GetCounter()] = std::move(fresh);
    return rows;
}

// Calls `visit(row)` for every own-class row this bot can learn now. The need, the chooser's trainer list and its search
// range all read this one list, so they cannot disagree.
template <class Visit>
void ForEachLearnableClassSpell(Player const* bot, Visit&& visit)
{
    for (ClassRow const* row : LearnableRows(bot))
        visit(*row);
}

// =====================================================================================================================
// The other trainer trips (mount, tradeskill, pet): one catalog of every trainer's own rows, read once, and a per-bot
// cache of the rows that are due now (the price is compared on every ask, as the class list does).
// =====================================================================================================================

struct CatalogRow
{
    uint32_t entry = 0;
    uint32_t spellId = 0;
    uint32_t taught = 0;
    uint32_t cost = 0;
    uint32_t reqSkillLine = 0;
    uint32_t reqSkillRank = 0;
    uint8_t reqLevel = 0;
    std::array<uint32_t, 3> reqAbility = {};
    Trainer::Type kind = Trainer::Type::None;
    bool riding = false;
    bool pet = false;
    TrainerSpell view;                   // the row in the shape the trainer values and the action read
};

struct TrainerCatalog
{
    std::vector<CatalogRow> rows;
    std::set<uint32_t> requiredSkills;
    // state key: the spell ids each trip type's rows depend on (known, taught, prerequisites)
    std::array<std::vector<uint32_t>, 4> relevantSpellsByType;
};

// A row that teaches a pet ability, read from the spell's own effects (the trainer's helper asserts the spell exists,
// which a stale trainer row must not do at boot).
bool TeachesPetAbilitySafe(SpellInfo const* info)
{
    if (!info)
        return false;
    for (SpellEffectInfo const& effect : info->GetEffects())
        if ((effect.Effect == SPELL_EFFECT_LEARN_SPELL || effect.Effect == SPELL_EFFECT_LEARN_PET_SPELL) &&
            effect.TriggerSpell && sSpellMgr->GetSpellInfo(effect.TriggerSpell, DIFFICULTY_NONE) &&
            sSpellMgr->IsPetAbility(effect.TriggerSpell))
            return true;
    return false;
}

bool IsRidingSpellRow(uint32_t spellId)
{
    SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!info)
        return false;
    for (SpellEffectInfo const& effect : info->GetEffects())
        if (effect.IsEffect(SPELL_EFFECT_SKILL) && effect.MiscValue == SKILL_RIDING)
            return true;
    return false;
}

bool RowMatchesTrainerType(CatalogRow const& row, TrainerType type)
{
    if (type == TRAINER_TYPE_MOUNTS)
        return row.riding && row.kind != Trainer::Type::Pet;
    if (type == TRAINER_TYPE_TRADESKILLS)
        return row.kind == Trainer::Type::Tradeskill;
    if (type == TRAINER_TYPE_PETS)
        return row.kind == Trainer::Type::Pet || row.pet;
    return false;
}

TrainerCatalog const& Catalog()
{
    static TrainerCatalog const catalog = []()
    {
        TrainerCatalog out;
        std::array<std::set<uint32_t>, 4> relevantByType;
        for (auto const& [entry, info] : ObjectMgr::instance()->GetCreatureTemplates())
        {
            if (!(info.npcflag & UNIT_NPC_FLAG_TRAINER))
                continue;
            uint32_t const trainerId = ObjectMgr::instance()->GetCreatureDefaultTrainer(entry);
            Trainer::Trainer const* trainer = trainerId ? ObjectMgr::instance()->GetTrainer(trainerId) : nullptr;
            if (!trainer)
                continue;
            for (Trainer::Spell const& spell : trainer->GetSpells())
            {
                CatalogRow row;
                row.entry = entry;
                row.spellId = spell.SpellId;
                row.taught = TaughtSpell(spell.SpellId);
                row.cost = spell.MoneyCost;
                row.reqLevel = spell.ReqLevel;
                row.reqSkillLine = spell.ReqSkillLine;
                row.reqSkillRank = spell.ReqSkillRank;
                for (std::size_t i = 0; i < row.reqAbility.size() && i < spell.ReqAbility.size(); ++i)
                    row.reqAbility[i] = spell.ReqAbility[i];
                row.view.spell = row.spellId;
                row.view.spellCost = row.cost;
                row.view.reqSkill = row.reqSkillLine;
                row.view.reqSkillValue = row.reqSkillRank;
                row.view.reqLevel = row.reqLevel;
                row.kind = trainer->GetType();
                row.riding = IsRidingSpellRow(spell.SpellId);
                row.pet = TeachesPetAbilitySafe(sSpellMgr->GetSpellInfo(spell.SpellId, DIFFICULTY_NONE));
                if (row.reqSkillLine)
                    out.requiredSkills.insert(row.reqSkillLine);
                if (row.riding)
                    out.requiredSkills.insert(SKILL_RIDING);
                for (uint32_t type = 1; type <= 3; ++type)
                    if (RowMatchesTrainerType(row, TrainerType(type)))
                    {
                        relevantByType[type].insert(row.spellId);
                        if (row.taught)
                            relevantByType[type].insert(row.taught);
                        for (uint32_t req : row.reqAbility)
                            if (req)
                                relevantByType[type].insert(req);
                    }
                out.rows.push_back(row);
            }
        }
        for (uint32_t type = 1; type <= 3; ++type)
            out.relevantSpellsByType[type].assign(relevantByType[type].begin(), relevantByType[type].end());
        return out;
    }();
    return catalog;
}

bool RowDueIgnoringMoney(Player const* bot, CatalogRow const& row)
{
    bool const known = town::TrainerRowAlreadyKnown(bot, row.spellId) ||
        town::TrainerSpellRefusalRemembered(bot, row.entry, row.spellId);
    bool const classRaceOk = bot->IsSpellFitByClassAndRace(row.spellId);
    bool prereqsOk = !row.reqSkillLine || bot->GetSkillValue(row.reqSkillLine) >= row.reqSkillRank;
    for (uint32_t req : row.reqAbility)
        if (req && !bot->HasSpell(req))
            prereqsOk = false;
    return ai::TrainerRankDueAndAffordable(known, bot->GetLevel(), row.reqLevel, classRaceOk, prereqsOk,
        row.cost, 1.0f, UINT32_MAX);
}

bool TradeRowFitsBot(Player const* bot, CatalogRow const& row)
{
    // A pool bot's trip must not chase a first-rank primary outside its AutoProfessions pair: the visit would refuse
    // it, so the need, the chooser and the visit agree.
    if (!TortoiseBots::autoprofs::TrainerRowFitsPlan(bot, row.spellId))
        return false;
    if (!row.reqSkillLine)
        return true;
    if (bot->HasSkill(row.reqSkillLine))
        return true;
    // A first-rank primary the bot could still take up, but never a third (the factory grants two).
    return row.reqSkillRank == 0 && IsPrimaryProfessionSkill(row.reqSkillLine) &&
        bot->GetFreePrimaryProfessionPoints() > 0;
}

TrainerStateKey GenericStateKey(Player const* bot, TrainerType type)
{
    TrainerStateKey key;
    key.level = bot->GetLevel();
    std::vector<uint32_t> const& relevant = Catalog().relevantSpellsByType[uint32_t(type) & 3u];
    key.knownSpells = TrainerSpellKnowledge(relevant, [bot](uint32_t id) { return bot->HasSpell(id); });
    for (uint32_t skill : Catalog().requiredSkills)
        key.requiredSkills = key.requiredSkills * 1000003u + bot->GetSkillValue(skill);
    key.requiredSkills = key.requiredSkills * 1000003u + bot->GetFreePrimaryProfessionPoints();
    // The pair rule above reads these two: a reload of AutoProfessions or a bot that changes pool status rebuilds.
    key.requiredSkills = key.requiredSkills * 1000003u + (TortoiseBots::autoprofs::Enabled() ? 1u : 0u);
    key.requiredSkills = key.requiredSkills * 1000003u + (TortoiseBots::BotMgr::Instance().IsPoolBot(bot->GetGUID()) ? 1u : 0u);
    if (type == TRAINER_TYPE_PETS)
        key.requiredSkills = key.requiredSkills * 1000003u + town::PetSpellKnowledgeStamp(bot);
    key.requiredSkills = key.requiredSkills * 1000003u + town::TrainerRefusalRevision();
    return key;
}

struct GenericKindRows
{
    TrainerStateKey key;
    bool built = false;
    std::vector<std::pair<int32_t, uint32_t>> rows; // entry, cheapest due price
};

std::mutex& GenericCacheLock()
{
    static std::mutex lock;
    return lock;
}

std::unordered_map<uint64_t, GenericKindRows>& GenericCache()
{
    static std::unordered_map<uint64_t, GenericKindRows> cache;
    return cache;
}

uint64_t GenericCacheKey(Player const* bot, TrainerType type)
{
    return uint64_t(bot->GetGUID().GetCounter()) * 8u + uint64_t(type);
}

// The trainer entries of one type with a row this bot can learn now, the price left out (the ask compares it against the
// purse it may spend). Cached per bot and type on the level, the known spells and the skills the catalog names.
std::vector<std::pair<int32_t, uint32_t>> GenericTrainerRows(Player const* bot, TrainerType type)
{
    std::lock_guard<std::mutex> guard(GenericCacheLock());
    if (GenericCache().size() > 4096) // a long-lived realm drops the states of bots that logged out long ago
        GenericCache().clear();
    GenericKindRows& cached = GenericCache()[GenericCacheKey(bot, type)];
    TrainerStateKey const now = GenericStateKey(bot, type);
    if (cached.built && cached.key == now)
        return cached.rows;

    cached.key = now;
    cached.built = true;
    cached.rows.clear();
    std::map<int32_t, uint32_t> cheapest;
    for (CatalogRow const& row : Catalog().rows)
    {
        if (!RowMatchesTrainerType(row, type))
            continue;
        if (type == TRAINER_TYPE_TRADESKILLS && !TradeRowFitsBot(bot, row))
            continue;
        if (!RowDueIgnoringMoney(bot, row))
            continue;
        auto found = cheapest.find(int32_t(row.entry));
        if (found == cheapest.end() || row.cost < found->second)
            cheapest[int32_t(row.entry)] = row.cost;
    }
    cached.rows.assign(cheapest.begin(), cheapest.end());
    return cached.rows;
}

bool ManualBool(ai::AiObjectContext* context, std::string const& key)
{
    if (!context)
        return false;
    if (ai::Value<bool>* value = context->GetValue<bool>("manual bool", key))
        return value->Get();
    return false;
}

time_t ManualTime(ai::AiObjectContext* context, std::string const& key)
{
    if (!context)
        return 0;
    if (ai::Value<time_t>* value = context->GetValue<time_t>("manual time", key))
        return value->Get();
    return 0;
}

float TrainerTripWindow(Player const* bot, PlayerbotAI* ai, TrainerType type)
{
    bool const masterless = sRandomBotFacade.IsFreeBot(bot->GetGUID().GetCounter()) && !ai->HasRealPlayerMaster();
    if (type == TRAINER_TYPE_CLASS)
        return ClassTrainerRequestMaxDistance(masterless, bot->GetLevel(), LearnableClassSpells(bot), 10000.0f);
    return CampRequestMaxDistance(masterless, bot->GetLevel(), 10000.0f);
}

bool AnyActiveTrainerInReach(Player* bot, std::vector<int32_t> const& entries, float window,
    ai::TravelProbeCache& reachProbe)
{
    if (entries.empty())
        return false;
    return reachProbe.Get([&]()
    {
        ai::PlayerTravelInfo const info(bot);
        // Same search the chooser runs for the request: one acceptance rule for the need and the pick.
        ai::PartitionedTravelList const found = sTravelMgr.GetPartitions(ai::WorldPosition(bot),
            ai::travelPartitions, info, uint32_t(ai::TravelDestinationPurpose::Trainer), entries, false, window);
        for (auto const& [partition, points] : found)
            for (ai::TravelPoint const& point : points)
                if (ai::TravelDestination* trainer = std::get<0>(point); trainer && trainer->IsActive(bot, info))
                    return true;
        return false;
    });
}

// item id -> the vendor creatures that sell it, for the own-race mount items only (the rest of a vendor's stock is not a
// mount errand). Built once at boot; the per-race and tier list reads it instead of rescanning every template.
std::map<uint32_t, std::vector<int32_t>> const& MountVendorItemIndex()
{
    static std::map<uint32_t, std::vector<int32_t>> const index = []()
    {
        std::set<uint32_t> mountItems;
        for (uint8_t race = 1; race <= 10; ++race)
            for (MountShopPolicy::MountTier tier :
                { MountShopPolicy::MountTier::Normal, MountShopPolicy::MountTier::Epic })
                for (uint32_t item : MountShopPolicy::GetRacialMounts(race, tier))
                    mountItems.insert(item);

        std::map<uint32_t, std::vector<int32_t>> out;
        for (auto const& [entry, info] : ObjectMgr::instance()->GetCreatureTemplates())
        {
            if (!(info.npcflag & UNIT_NPC_FLAG_VENDOR))
                continue;
            VendorItemData const* items = ObjectMgr::instance()->GetNpcVendorItemList(entry);
            if (!items)
                continue;
            for (uint32_t slot = 0; slot < items->GetItemCount(); ++slot)
            {
                VendorItem const* item = items->GetItem(slot);
                if (item && mountItems.count(item->item))
                    out[item->item].push_back(int32_t(entry));
            }
        }
        return out;
    }();
    return index;
}

} // namespace

uint32_t CreaturePurposes(CreatureTemplate const& info)
{
    if (!(info.npcflag & UNIT_NPC_FLAG_TRAINER))
        return 0;
    uint32_t const trainerId = ObjectMgr::instance()->GetCreatureDefaultTrainer(info.Entry);
    return trainerId && ObjectMgr::instance()->GetTrainer(trainerId) ? kTrainerPurpose : 0;
}

uint32_t GameObjectPurposes(GameObjectTemplate const& info)
{
    // Only with TortoiseBots.World.GatherTrips on (the default): the guild-order farm search (GetOrderZonePartitions) reads these
    // destinations too, so with the key off the destination list stays as without the trips. The map is built once at boot.
    if (!GatherIndexOn() || info.type != GAMEOBJECT_TYPE_CHEST)
        return 0;
    // The lock as the host errand reads it (TbHostProfession BuildGoNodeFacts): the first skill key names the skill.
    LockEntry const* lock = sLockStore.LookupEntry(info.GetLockId());
    if (!lock)
        return 0;
    for (uint32 i = 0; i < MAX_LOCK_CASE; ++i)
        if (lock->Type[i] == LOCK_KEY_SKILL)
            return GatherPurposeForLockSkill(uint32_t(SkillByLockType(LockType(lock->Index[i]))));
    return 0;
}

std::vector<int32_t> AvailableClassTrainers(Player const* bot, uint32_t spendable)
{
    std::set<int32_t> entries;
    ForEachLearnableClassSpell(bot, [&](ClassRow const& row)
    {
        if (RankFitsPurse(ReadRow(bot, row).cost, spendable))
            entries.insert(int32_t(row.entry));
    });
    return std::vector<int32_t>(entries.begin(), entries.end());
}

uint32_t LearnableClassSpells(Player const* bot)
{
    std::set<uint32_t> spells;
    ForEachLearnableClassSpell(bot, [&](ClassRow const& row) { spells.insert(row.spellId); });
    return uint32_t(spells.size());
}

// =====================================================================================================================
// The trainer values ("trainable spells", "train cost"): the same rows the trip and the visit count, one list per bot and
// trainer type. The full build's TrainerValues.cpp scanned every trainer template for its spell map; ForeverCore's trainer
// store has no template rows, and the class/trade/pet catalogs above already hold the world half, so the values read here.
// =====================================================================================================================

namespace
{

// The full build keyed its spell map by (spell, cost, required skill, rank, level): two trainers that sell the same rank
// are one rank to reserve gold for.
std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t> TrainableSpellKey(TrainerSpell const& row)
{
    return std::make_tuple(row.spell, row.spellCost, row.reqSkill, row.reqSkillValue, row.reqLevel);
}

std::vector<TrainerSpell const*> CollectTrainableSpellRows(Player const* bot, uint32_t type)
{
    std::vector<TrainerSpell const*> rows;
    std::set<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> seen;
    auto add = [&rows, &seen](TrainerSpell const& row)
    {
        if (seen.insert(TrainableSpellKey(row)).second)
            rows.push_back(&row);
    };
    bool const allTypes = type > uint32_t(TRAINER_TYPE_PETS);
    if (type == TRAINER_TYPE_CLASS || allTypes)
        ForEachLearnableClassSpell(bot, [&add](ClassRow const& row) { add(row.view); });
    if (type != TRAINER_TYPE_CLASS)
        for (uint32_t kind = 1; kind <= 3; ++kind)
        {
            if (!allTypes && kind != type)
                continue;
            for (CatalogRow const& row : Catalog().rows)
            {
                if (!RowMatchesTrainerType(row, TrainerType(kind)))
                    continue;
                if (TrainerType(kind) == TRAINER_TYPE_TRADESKILLS && !TradeRowFitsBot(bot, row))
                    continue;
                if (!RowDueIgnoringMoney(bot, row))
                    continue;
                add(row.view);
            }
        }
    return rows;
}

struct TrainableSpellCache
{
    TrainerStateKey key;
    bool built = false;
    std::vector<TrainerSpell const*> rows;
};

std::mutex& TrainableSpellLock()
{
    static std::mutex lock;
    return lock;
}

std::unordered_map<uint64_t, TrainableSpellCache>& TrainableSpellCacheByBot()
{
    static std::unordered_map<uint64_t, TrainableSpellCache> cache;
    return cache;
}

} // namespace

std::vector<TrainerSpell const*> TrainableSpellRows(Player const* bot, uint32_t type)
{
    if (!bot)
        return {};
    if (type > uint32_t(TRAINER_TYPE_PETS))
        return CollectTrainableSpellRows(bot, type);

    TrainerType const trainerType = static_cast<TrainerType>(type);
    TrainerStateKey const now = type == TRAINER_TYPE_CLASS
        ? KeyOf(bot, ClassRows(bot->GetClass()))
        : GenericStateKey(bot, trainerType);
    std::lock_guard<std::mutex> guard(TrainableSpellLock());
    if (TrainableSpellCacheByBot().size() > 4096) // a long-lived realm drops the states of bots that logged out long ago
        TrainableSpellCacheByBot().clear();
    TrainableSpellCache& cached = TrainableSpellCacheByBot()[uint64_t(bot->GetGUID().GetCounter()) * 8u + type];
    if (cached.built && cached.key == now)
        return cached.rows;
    cached.key = now;
    cached.built = true;
    cached.rows = CollectTrainableSpellRows(bot, type);
    return cached.rows;
}

uint32_t TrainableSpellCost(Player const* bot, uint32_t type)
{
    uint32_t total = 0;
    for (TrainerSpell const* row : TrainableSpellRows(bot, type))
        total += row->spellCost;
    return total;
}

std::vector<int32_t> AvailableTrainerEntries(Player* bot, uint32_t type, uint32_t spendable)
{
    std::vector<int32_t> entries;
    if (!bot || type == TRAINER_TYPE_CLASS)
        return entries;
    for (auto const& [entry, cost] : GenericTrainerRows(bot, TrainerType(type)))
        if (cost <= spendable)
            entries.push_back(entry);
    return entries;
}

uint32_t TrainerTripSpendable(PlayerbotAI* ai, uint32_t type)
{
    TrainerType const visitType =
        type == TRAINER_TYPE_MOUNTS ? TRAINER_TYPE_CLASS : static_cast<TrainerType>(type);
    return ai::TrainerSpendableMoney(ai, visitType);
}

std::vector<int32_t> MountVendorEntries(Player* bot)
{
    if (!bot)
        return {};
    bool const epic = mountshop::IsEpicTier(bot->GetLevel());
    uint32_t const key = (uint32_t(bot->GetRace()) << 1) | (epic ? 1u : 0u);

    static std::mutex mutex;
    static std::map<uint32_t, std::vector<int32_t>> cache;
    std::lock_guard<std::mutex> guard(mutex);
    auto found = cache.find(key);
    if (found != cache.end())
        return found->second;

    std::set<int32_t> entries;
    auto const& index = MountVendorItemIndex();
    for (uint32_t item : MountShopPolicy::GetRacialMounts(bot->GetRace(),
             epic ? MountShopPolicy::MountTier::Epic : MountShopPolicy::MountTier::Normal))
    {
        auto const it = index.find(item);
        if (it != index.end())
            entries.insert(it->second.begin(), it->second.end());
    }
    cache[key] = std::vector<int32_t>(entries.begin(), entries.end());
    return cache[key];
}

void WarmTravelErrandData()
{
    (void)Catalog();
    (void)MountVendorItemIndex();
}

ai::PartitionedTravelList ClassTrainerSearch(ai::WorldPosition const& center, ai::PlayerTravelInfo const& info,
    std::vector<int32> const& entries, float window)
{
    return sTravelMgr.GetPartitions(center, ai::travelPartitions, info, kTrainerPurpose, entries, false, window);
}

float GatherRequestWindow(bool masterless)
{
    return masterless ? kGatherRequestWindowYd : 10000.0f;
}

bool KeptAreaKey(ai::WorldPosition const* spawn, uint16_t& key)
{
    if (!spawn)
        return false;
    std::shared_lock<std::shared_mutex> guard(SpawnAreaLock());
    auto const it = SpawnAreaKeys().find(spawn);
    if (it == SpawnAreaKeys().end())
        return false;
    key = it->second;
    return true;
}

bool KeepAreaKey(ai::WorldPosition const* spawn, Map const* botMap, uint16_t& key)
{
    if (!spawn || !AreaReadAllowed(botMap && botMap->GetId() == spawn->GetMapId(),
            botMap && botMap->IsGridLoaded(spawn->getX(), spawn->getY())))
        return false;
    // The terrain read, outside the lock, on a loaded grid only (see the header): the caller is a bot's update thread.
    key = AreaKeyFromTerrain(*spawn, [](uint32 mapId, float x, float y, float z)
        { return TerrainMgr::Instance().GetAreaId(PhasingHandler::GetEmptyPhaseShift(), mapId, x, y, z); });
    std::unique_lock<std::shared_mutex> guard(SpawnAreaLock());
    SpawnAreaKeys().emplace(spawn, key);
    return true;
}

// Review of b7b5392f0 (medium 1): an area read only on a loaded grid left a good node in a grid no bot or player had
// loaded out of every search. Every gather spawn's area is read once at boot instead, on the world thread before any
// map or bot updates (OnWorldInitialized), grid by grid: the grid's terrain (map and vmap) is loaded first, so the read
// is the tile's real area, WMO included, then released, and the released grids are freed every kBootFillCleanupEvery
// grids, so at most that many stay in memory. The loaded-grid read on the bot's thread stays for any spawn still
// missing a key.
void FillGatherSpawnAreasAtBoot()
{
    if (!GatherIndexOn())
        return;
    auto const started = std::chrono::steady_clock::now();
    // Spawns by map, then by terrain grid (gx, gy as Map::EnsureGridCreated derives them from the GridCoord).
    std::map<uint32_t, std::map<std::pair<int32, int32>, std::vector<ai::WorldPosition const*>>> byGrid;
    sTravelMgr.ForEachDestinationPoint(kGatherMiningPurpose | kGatherHerbalismPurpose, [&](ai::WorldPosition const* spawn)
    {
        uint16_t key = 0;
        if (!spawn || !spawn->isValid() || KeptAreaKey(spawn, key))
            return;
        GridCoord const cell = Trinity::ComputeGridCoord(spawn->getX(), spawn->getY());
        byGrid[spawn->GetMapId()][{ int32(MAX_NUMBER_OF_GRIDS - 1) - int32(cell.x_coord),
            int32(MAX_NUMBER_OF_GRIDS - 1) - int32(cell.y_coord) }].push_back(spawn);
    });
    std::size_t spawns = 0, grids = 0;
    for (auto const& [mapId, cells] : byGrid)
    {
        std::shared_ptr<TerrainInfo> const terrain = TerrainMgr::Instance().LoadTerrain(mapId);
        if (!terrain)
            continue;
        std::size_t sinceCleanup = 0;
        for (auto const& [cell, points] : cells)
        {
            terrain->LoadMapAndVMap(cell.first, cell.second);
            for (ai::WorldPosition const* spawn : points)
            {
                // The loaded tile's own answer, asked of the terrain (never the spawn's cached area, review of 8028ba2f7).
                uint16_t const key = AreaKeyFromTerrain(*spawn, [&terrain](uint32 mapId, float x, float y, float z)
                    { return terrain->GetAreaId(PhasingHandler::GetEmptyPhaseShift(), mapId, x, y, z); });
                std::unique_lock<std::shared_mutex> guard(SpawnAreaLock());
                SpawnAreaKeys().emplace(spawn, key);
                ++spawns;
            }
            terrain->UnloadMap(cell.first, cell.second);
            ++grids;
            if (++sinceCleanup >= kBootFillCleanupEvery)
            {
                terrain->CleanUpGrids(kBootFillCleanupElapsedMs);   // frees the released grids now
                sinceCleanup = 0;
            }
        }
        terrain->CleanUpGrids(kBootFillCleanupElapsedMs);
    }
    uint32 const ms = uint32(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
    TC_LOG_INFO("server.loading", "TortoiseBots: gather spawn areas read at boot: {} spawns over {} grids in {} ms", spawns,
        grids, ms);
}

KeptAreaPosition SpawnWithKeptArea(ai::WorldPosition const* spawn, Map const* botMap)
{
    uint16_t key = 0;
    if (!KeptAreaKey(spawn, key) && !KeepAreaKey(spawn, botMap, key))
        key = 0;   // unknown, not kept (see the header)
    return KeptAreaPosition(*spawn, key);
}

// The herb and ore nodes standing in the bot's sight list, resolved once (one pass, one object lookup per guid): the
// collection asks every in-sight candidate against this list (NodeStandsAmong) instead of re-reading the sight list.
static std::vector<StandingNode> StandingGatherNodes(PlayerbotAI* ai)
{
    std::vector<StandingNode> out;
    if (!ai)
        return out;
    auto const& purposes = PurposeMap();
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("nearest game objects no los")->Get())
    {
        if (!guid.IsGameObject())
            continue;
        auto const purpose = purposes.find(-int32(guid.GetEntry()));
        if (purpose == purposes.end() || !(purpose->second & (kGatherMiningPurpose | kGatherHerbalismPurpose)))
            continue;
        if (GameObject* go = ai->GetGameObject(guid))
            out.push_back({ guid.GetEntry(), go->GetPositionX(), go->GetPositionY() });
    }
    return out;
}

namespace
{
// Every herb and ore spawn of the world by a 4 yd cell, built once: GatherSpawnLive finds the spawn ids at a static
// TravelMgr spawn point (the same game-object data, so the same coordinates).
struct GatherSpawnRef
{
    uint64_t spawnId;
    float x;
    float y;
};
constexpr float kGatherSpawnCellYd = 4.0f;
uint64_t GatherSpawnCellKey(uint32_t mapId, int32_t cx, int32_t cy)
{
    return (uint64_t(mapId) << 48) | (uint64_t(uint32_t(cx) & 0xFFFFFFu) << 24) | uint64_t(uint32_t(cy) & 0xFFFFFFu);
}
std::unordered_map<uint64_t, std::vector<GatherSpawnRef>> const& GatherSpawnCells()
{
    static std::unordered_map<uint64_t, std::vector<GatherSpawnRef>> const cells = []
    {
        std::unordered_map<uint64_t, std::vector<GatherSpawnRef>> out;
        auto const& purposes = PurposeMap();
        for (auto const& [spawnId, data] : sObjectMgr->GetAllGameObjectData())
        {
            auto const it = purposes.find(-int32(data.id));
            if (it == purposes.end() || !(it->second & (kGatherMiningPurpose | kGatherHerbalismPurpose)))
                continue;
            float const x = data.spawnPoint.GetPositionX();
            float const y = data.spawnPoint.GetPositionY();
            out[GatherSpawnCellKey(data.mapId, int32_t(std::floor(x / kGatherSpawnCellYd)),
                int32_t(std::floor(y / kGatherSpawnCellYd)))].push_back({ uint64_t(spawnId), x, y });
        }
        return out;
    }();
    return cells;
}
}

bool GatherSpawnLive(Player* bot, ai::WorldPosition const& spawn)
{
    if (!bot)
        return true;
    Map* map = bot->GetMap();
    if (!map || map->GetId() != spawn.GetMapId())
        return true;
    auto const& cells = GatherSpawnCells();
    int32_t const cx = int32_t(std::floor(spawn.getX() / kGatherSpawnCellYd));
    int32_t const cy = int32_t(std::floor(spawn.getY() / kGatherSpawnCellYd));
    std::int64_t const now = std::int64_t(GameTime::GetGameTime());
    bool any = false;
    for (int32_t dx = -1; dx <= 1; ++dx)
        for (int32_t dy = -1; dy <= 1; ++dy)
        {
            auto const it = cells.find(GatherSpawnCellKey(spawn.GetMapId(), cx + dx, cy + dy));
            if (it == cells.end())
                continue;
            for (GatherSpawnRef const& ref : it->second)
            {
                float const ddx = ref.x - spawn.getX();
                float const ddy = ref.y - spawn.getY();
                if (ddx * ddx + ddy * ddy > 1.0f)
                    continue;
                any = true;
                bool const pooled = sPoolMgr->IsPartOfAPool<GameObject>(ref.spawnId) != 0;
                bool const pooledSpawned = !pooled || map->GetPoolData().IsSpawnedObject<GameObject>(ref.spawnId);
                if (tbhost::guild_order_farm::FarmNodeLive(ref.spawnId, pooled, pooledSpawned,
                        std::int64_t(map->GetGORespawnTime(ref.spawnId)), now))
                    return true;
            }
        }
    return !any;
}

bool GatherNodeStandsAt(PlayerbotAI* ai, uint32_t goEntry, ai::WorldPosition const& spawn)
{
    if (!ai)
        return false;
    // Pooled ores and herbs share spawn points, so a same-purpose alternate
    // standing at `spawn` keeps the trip alive alongside the picked entry.
    auto const& purposes = PurposeMap();
    auto const targetIt = purposes.find(-int32(goEntry));
    uint32_t const targetPurpose = (targetIt != purposes.end())
        ? (targetIt->second & (kGatherMiningPurpose | kGatherHerbalismPurpose))
        : 0;
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("nearest game objects no los")->Get())
    {
        if (!guid.IsGameObject())
            continue;
        if (guid.GetEntry() != goEntry)
        {
            if (!targetPurpose)
                continue;
            auto const otherIt = purposes.find(-int32(guid.GetEntry()));
            if (otherIt == purposes.end() || !(otherIt->second & targetPurpose))
                continue;
        }
        GameObject* go = ai->GetGameObject(guid);
        if (go && NodeStandsAtSpawn(true, ai::WorldPosition(go).sqDistance2d(spawn), ai::kEmptyGatherSpotRadiusYd))
            return true;
    }
    return false;
}

void NoteGatherSpawnUnreachable(PlayerbotAI* ai, Player const* bot, uint32_t purpose, ai::WorldPosition const& spawn)
{
    if (!ai || !bot)
        return;
    long long const nowMs = SteadyMs();
    std::lock_guard<std::mutex> guard(GatherProbeLock());
    GatherProbeSlot& slot = GatherProbeSlots()[{ bot->GetGUID().GetCounter(), purpose }];
    slot.touchedMs = nowMs;
    // Every refusal is kept while they still belong to here (review of 42152385): no fixed book that evicts.
    if (slot.refused.empty() || !RefusalsHold(bot, slot.refusedOrigin, slot.refusedSinceMs, nowMs))
    {
        slot.refused.clear();
        slot.refusedOrigin = OriginOf(bot);
        slot.refusedSinceMs = nowMs;
    }
    if (std::find(slot.refused.begin(), slot.refused.end(), &spawn) == slot.refused.end())
        slot.refused.push_back(&spawn);
    // The stored answer was built from candidates that included this spawn: the next ask searches again (a search still
    // running keeps going; its result lacks this refusal, and the pick refuses the spawn again if it comes back).
    slot.answer = false;
    slot.answeredMs = 0;
    slot.candidates.clear();
}

GatherSearchResult GatherNodeSearch(ai::WorldPosition const& center, ai::PlayerTravelInfo const& info,
    uint32 purpose, float window, GatherSearchMemory const& memory)
{
    // The destinations GetPartitions starts from (GetDestinations), under the same shared worker slot, but not filtered by
    // IsPossible: that judges the node at its closest spawn only, so its area ceiling or outgrown-zone rule could drop a
    // whole node although a farther spawn in the window passes (#511, review of 439867098). The node rules (skill, grey,
    // lock) run once per node (IsPossibleAt with no point); the location rules run per spawn (IsPossibleAt at the spawn),
    // then IsLocationLevelValid for the purpose (TbGatherTripPlan.h PickSpawns: the bot's map, the window). The nearest
    // kGatherSpawnsPerEntry passing spawns are kept, each under its own distance partition (review of 4eba29dd5,
    // medium 2). Both location rules read the spawn's area through its kept key (KeptAreaPosition), never the terrain
    // (review of 64145bd1f, high); a spawn without one does not pass and is handed back to be read on the bot's thread.
    GatherSearchResult result;
    // IsLocationLevelValid reads the area-level table; until it is frozen (boot) GetAreaLevel may still write it.
    if (!sTravelMgr.AreaLevelsFrozen())
        return result;
    std::vector<std::pair<float, ai::WorldPosition const*>> missing;
    ai::TravelPointList keptInSight;
    ai::TravelPointList keptBeyond;
    sTravelMgr.GetPartitionsLock();
    for (ai::TravelDestination* dest : sTravelMgr.GetDestinations(info, purpose, {}, false, window))
    {
        auto const* node = dynamic_cast<ai::GatherTravelDestination const*>(dest);
        if (!node || !node->IsPossibleAt(info, nullptr))
            continue;
        // A node the bot had parked when it asked is skipped before the pick (review of 8907ec633): parked nodes must not
        // take the per-node places and hide a usable node farther away.
        if (ai::IsErrandParked(purpose, node->GetEntry(), memory.nowMs, memory.errandParks.data(),
                uint32_t(memory.errandParks.size())))
            continue;
        std::vector<ai::WorldPosition*> const spawns = node->GetPoints();
        std::vector<SpawnCandidate> candidates(spawns.size());
        for (std::size_t i = 0; i < spawns.size(); ++i)
        {
            ai::WorldPosition const* spawn = spawns[i];
            SpawnCandidate& c = candidates[i];
            c.sameMap = spawn && spawn->GetMapId() == center.GetMapId();
            c.distance = c.sameMap ? spawn->distance(center) : 0.0f;
            if (!c.sameMap || (window > 0.0f && c.distance > window))
                continue;
            // The empty-spot memory as the bot had it when it asked (medium 2): a remembered spawn never takes a kept place.
            c.rememberedEmpty = ai::IsDeathPositionAvoided(spawn->GetMapId(), spawn->getX(), spawn->getY(), memory.nowMs,
                memory.emptySpots.data(), uint32_t(memory.emptySpots.size()));
            c.inSight = InSightOfOrigin(c.distance, memory.sightYd);
            // The pick's death-spot refusal, before the cut (review of 2de4d5ef8, medium 2).
            c.deathSpotAvoided = ai::IsDeathPositionAvoided(spawn->GetMapId(), spawn->getX(), spawn->getY(), memory.nowMs,
                memory.deathSpots.data(), uint32_t(memory.deathSpots.size()));
            c.unreachable = std::binary_search(memory.refused.begin(), memory.refused.end(), spawn, std::less<>());
            if (c.rememberedEmpty || c.deathSpotAvoided || c.unreachable)
                continue;
            uint16_t areaKey = 0;
            if (!KeptAreaKey(spawn, areaKey))
            {
                missing.emplace_back(c.distance, spawn);
                continue;
            }
            KeptAreaPosition const at(*spawn, areaKey);
            // The pick's enemy-home-zone refusal, before the cut, through the kept area (static AreaTable data).
            c.enemyHomeZone = at.IsEnemyHomeZoneFor(info.GetTeam());
            // The pick's hostile-town refusal, before the cut (review of a024157fd, medium 1): the same check and radius
            // as the chooser (60 yd, neutral towns open), from the bot's team and faction template (static data).
            c.hostileTown = memory.avoidHostileTowns &&
                spawn->IsGuardedHostileTownForFaction(memory.team, memory.factionTemplateId, 60.0f, false);
            c.levelValid = !c.enemyHomeZone && !c.hostileTown && node->IsPossibleAt(info, &at) &&
                ai::TravelMgr::IsLocationLevelValid(at, info, purpose);
        }
        for (std::size_t i : PickSpawns(candidates, window))
            if (uint32_t const key = PartitionKeyFor(candidates[i].distance, ai::travelPartitions))
            {
                result.found[key].emplace_back(dest, spawns[i], candidates[i].distance);
                (candidates[i].inSight ? keptInSight : keptBeyond).emplace_back(dest, spawns[i], candidates[i].distance);
            }
    }
    sTravelMgr.GetPartitionsLock(false);
    // The collection's walk: every kept spawn, nearest first (review of a024157fd, medium 2: no fixed prefix). It is
    // bounded by the per-node caps of PickSpawns, and the collection stops at the first that passes.
    auto const byDistance = [](ai::TravelPoint const& p) { return std::get<2>(p); };
    ai::TravelPointList walk = std::move(keptInSight);
    for (ai::TravelPoint& p : keptBeyond)
        walk.push_back(std::move(p));
    std::size_t const kept = walk.size();
    result.nearest = NearestFirst(std::move(walk), kept, byDistance);
    // Only spawns on grids the bot's map had loaded when it asked (review of 80aa4eb3b): only those can be read there.
    for (auto const& [distance, spawn] : MissingOnLoadedGrids(std::move(missing), memory.loadedGrids, kGatherAreaMissMax,
             [](std::pair<float, ai::WorldPosition const*> const& m)
             { return Trinity::ComputeGridCoord(m.second->getX(), m.second->getY()).GetId(); },
             [](std::pair<float, ai::WorldPosition const*> const& m) { return m.first; }))
        result.missingArea.push_back(spawn);
    return result;
}

// The grids the bot's map has loaded within `window` of the bot, as sorted GridCoord ids (review of 80aa4eb3b). On the bot's
// own update thread: Map::IsGridLoaded per grid (no terrain read), at most (2 * radius + 1)^2 of them.
std::vector<uint32_t> LoadedGridsAround(Player* bot, float window)
{
    std::vector<uint32_t> out;
    Map const* map = bot ? bot->GetMap() : nullptr;
    if (!map)
        return out;
    GridCoord const center = Trinity::ComputeGridCoord(bot->GetPositionX(), bot->GetPositionY());
    int32 const radius = int32(std::ceil(window / SIZE_OF_GRIDS)) + 1;
    for (int32 dx = -radius; dx <= radius; ++dx)
        for (int32 dy = -radius; dy <= radius; ++dy)
        {
            int32 const gx = int32(center.x_coord) + dx;
            int32 const gy = int32(center.y_coord) + dy;
            if (gx < 0 || gy < 0 || gx >= MAX_NUMBER_OF_GRIDS || gy >= MAX_NUMBER_OF_GRIDS)
                continue;
            uint32 const id = GridCoord(uint32(gx), uint32(gy)).GetId();
            if (map->IsGridLoaded(id))
                out.push_back(id);
        }
    std::sort(out.begin(), out.end());
    return out;
}

// The need's log line (live check of 5fed5a8ea: a herb trip never showed and nothing said whether the need refused or
// found no node). Under GatherProbeLock. A collection is always written (at most one per bot and purpose every
// kGatherProbeTtlMs, or one per area fill); any other state only when it changes, so a bot that keeps asking with the
// same answer writes one line.
void NoteGatherNeed(GatherProbeSlot& slot, Player const* bot, GatherTripFacts const& facts, std::string const& state,
    bool always)
{
    if (!always && slot.lastNeedLog == state)
        return;
    slot.lastNeedLog = state;
    TC_LOG_INFO("tortoisebots", "[W7] gather-need bot={} purpose={} level={} skill={}/{} {}", bot->GetName(),
        facts.purpose == kGatherMiningPurpose ? "mining" : "herbalism", facts.level, facts.skill, facts.skillCap, state);
}

bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)
{
    if (!ai || !bot || !GatherSkillForPurpose(purpose))
        return false;

    GatherTripFacts facts;
    facts.purpose = purpose;
    facts.freeBot = sRandomBotFacade.IsFreeBot(bot);
    facts.realPlayerMaster = ai->HasRealPlayerMaster();
    facts.level = bot->GetLevel();
    // Owned bots and bots below level 10 never take a node trip: answered before the lock, and not logged.
    if (!facts.freeBot || facts.realPlayerMaster || facts.level < kGatherTripMinLevel)
        return false;
    facts.professionsOn = GatherTravelOn(GatherIndexOn(), GatherTripsOn());
    // Trips off (the default): answered here, before the lock, and not logged, exactly as without this code.
    if (!facts.professionsOn)
        return false;
    uint16 const skill = uint16(GatherSkillForPurpose(purpose));
    facts.hasSkill = bot->HasSkill(skill);
    facts.skill = bot->GetSkillValue(skill);
    facts.skillCap = bot->GetPureMaxSkillValue(skill);   // the rank's maximum, not level x 5 (GatherTripFacts::skillCap)
    facts.hasTool = TortoiseBots::autotools::HasRequiredGatherTool(uint32_t(skill),
        [bot](uint32_t id) { return bot->HasItemCount(id, 1, false); });   // as the gather errand (GatherTripFacts::hasTool)
    if (char const* refusal = GatherNeedRefusal(facts))
    {
        // A bot without the skill asks for it too (every free bot asks for both purposes): only a known skill is logged.
        if (facts.hasSkill)
        {
            std::lock_guard<std::mutex> guard(GatherProbeLock());
            GatherProbeSlot& slot = GatherProbeSlots()[{ bot->GetGUID().GetCounter(), purpose }];
            slot.touchedMs = SteadyMs();
            NoteGatherNeed(slot, bot, facts, std::string("answer=no reason=") + refusal, false);
        }
        return false;
    }

    // On a chosen trip of this purpose the need is the bot's own eligibility (above); the location-scoped probe below only
    // admits a trip (TbGatherTripPlan.h GatherNeedAnswer, review of 439867098 high 2).
    if (OnSelectedGatherTrip(ai, purpose))
        return GatherNeedAnswer(true, true, false);

    // Reach, as the Turtle need asked (activeNodeProbe): the shared node search runs in the background (never on this
    // thread, at most kGatherProbeBudget at a time), and its finished result is collected on a later ask with the cheap
    // live checks only (LiveSpawnPasses, nearest first, stop at the first pass), under the shared collection window.
    // Until then the bot keeps its last answer (none yet: no trip).
    float const window = GatherRequestWindow(facts.freeBot && !facts.realPlayerMaster);
    std::pair<uint64_t, uint32_t> const key{ bot->GetGUID().GetCounter(), purpose };
    long long const nowMs = SteadyMs();
    std::unique_lock<std::mutex> guard(GatherProbeLock());
    SweepGatherProbes(nowMs);
    GatherProbeSlot& slot = GatherProbeSlots()[key];
    slot.touchedMs = nowMs;
    // Refusals noted elsewhere, in another session or too long ago no longer apply (RefusalsStillHold).
    if (!slot.refused.empty() && !RefusalsHold(bot, slot.refusedOrigin, slot.refusedSinceMs, nowMs))
        slot.refused.clear();
    // A stored answer from another place, session or time is no answer (medium 1). Walking off the origin starts the
    // search backoff instead of an immediate re-search: the value asks every few seconds while the bot walks, so
    // clearing the answer alone turned every 50-yard step into another background search.
    if (slot.answeredMs && !OriginStillHolds(bot, slot.origin, slot.requestedMs, nowMs))
    {
        slot.answer = false;
        slot.answeredMs = 0;
        slot.candidates.clear();
        slot.retryAfterMs = nowMs + kGatherSearchBackoffMs;
    }
    bool const pending = slot.pending.valid();
    bool const done = pending && FutureDone(slot.pending);
    // A finished search is collected only when the shared window has room (high 1): otherwise it keeps for a later ask.
    bool const collectAllowed = done && TakeCollectSlot(GatherCollectWindow(), nowMs);
    bool const backoffActive = slot.retryAfterMs > nowMs;
    switch (NextProbeStep(slot.answeredMs != 0, nowMs - slot.answeredMs, pending, done,
        GatherProbesInFlight().load(), kGatherProbeBudget, collectAllowed, backoffActive))
    {
        case ProbeStep::Collect:
        {
            GatherSearchResult result = slot.pending.get();
            GatherProbeOrigin const origin = slot.origin;
            long long const requestedMs = slot.requestedMs;
            // Area reads allowed for this collection (shared window, kGatherAreaFillsPerWindow over all bots).
            std::size_t areaReadsAllowed = 0;
            while (areaReadsAllowed < result.missingArea.size() &&
                TakeWindowSlot(GatherAreaFillWindow(), nowMs, kGatherAreaFillsPerWindow))
                ++areaReadsAllowed;
            guard.unlock();
            bool answer = false;
            std::size_t areaKeysRead = 0;
            bool const held = OriginStillHolds(bot, origin, requestedMs, nowMs);
            if (held)
            {
                // The worker decided the static rules and prepared the walk (`nearest`, every kept spawn, nearest first:
                // reviews of 64145bd1f and a024157fd); here only the cheap live ones, stopping at the first pass.
                ai::TravelPointList const& points = result.nearest;
                uint32 const nowWorldMs = WorldTimer::getMSTime();
                float const sight = sPlayerbotAIConfig.sightDistance;
                // The standing nodes in sight, read once for the whole walk and only if some candidate needs them
                // (review of 776de27c3, medium): the walk is then candidates x a few standing nodes, not candidates x
                // the whole sight list.
                std::optional<std::vector<StandingNode>> standing;
                answer = FirstLivePass(points.size(), [&](std::size_t i)
                {
                    ai::TravelDestination* node = std::get<0>(points[i]);
                    ai::WorldPosition const* position = std::get<1>(points[i]);
                    if (!node || !position)
                        return false;
                    // Pool-empty or respawning spawn (#1261): never offered as a trip.
                    if (!GatherSpawnLive(bot, *position))
                        return false;
                    bool const withinSight = position->GetMapId() == bot->GetMapId() &&
                        bot->GetExactDist(position->getX(), position->getY(), position->getZ()) <= sight;
                    // Parked and remembered empty first (map lookups); seen at this spawn itself, not just its entry
                    // somewhere in sight (review of a592825b0, medium 2), only after both pass.
                    return LiveSpawnPassesInOrder(
                        [&] { return ai->IsErrandParked(purpose, node->GetEntry(), nowWorldMs); },
                        [&] { return ai->IsEmptyGatherSpot(position->GetMapId(), position->getX(), position->getY(),
                            nowWorldMs); },
                        withinSight,
                        [&]
                        {
                            if (!standing)
                                standing = StandingGatherNodes(ai);
                            return NodeStandsAmong(*standing, uint32(-node->GetEntry()), position->getX(),
                                position->getY(), ai::kEmptyGatherSpotRadiusYd);
                        });
                });
                // The spawns the worker could not judge: their area is read here, on the bot's own thread (high), within
                // the shared allowance, so the next search can judge them.
                // Only where the bot's map has the spawn's grid loaded (review of 789d83666): no terrain file is read
                // here, and the area is the loaded tile's own (WMO included). The others stay missing for a later ask.
                Map const* botMap = bot->GetMap();
                for (std::size_t i = 0; i < areaReadsAllowed; ++i)
                {
                    uint16_t key = 0;
                    if (!KeptAreaKey(result.missingArea[i], key) && KeepAreaKey(result.missingArea[i], botMap, key))
                        ++areaKeysRead;
                }
            }
            else
                result.found.clear();   // asked from elsewhere: dropped, the next ask searches again
            guard.lock();
            slot.answer = answer;
            // A result from here stands kGatherProbeTtlMs, nodes or none (no search every tick for a bot with no node);
            // one asked from elsewhere is dropped and the next ask searches again, and so is one whose collection read
            // area keys its search lacked (ReaskAfterAreaFill). Either dropped result starts the search backoff rather
            // than re-launching on the next 5 s ask.
            bool const answerKept = CollectedResultKept(held, ReaskAfterAreaFill(answer, areaKeysRead));
            slot.answeredMs = answerKept ? nowMs : 0;
            slot.retryAfterMs = answerKept ? 0 : nowMs + kGatherSearchBackoffMs;
            std::size_t found = 0;
            for (auto const& [partition, points] : result.found)
                found += points.size();
            slot.candidates = answer ? std::move(result.found) : ai::PartitionedTravelList();
            facts.nodeInReach = answer;
            NoteGatherNeed(slot, bot, facts, fmt::format("answer={} step=collect held={} spawns-kept={} walk={} "
                "area-missing={} area-read={}", answer ? "yes" : "no", held ? "yes" : "no", found, result.nearest.size(),
                result.missingArea.size(), areaKeysRead), true);
            break;
        }
        case ProbeStep::Launch:
        {
            slot.origin = OriginOf(bot);
            slot.requestedMs = nowMs;
            slot.retryAfterMs = 0;
            GatherProbesInFlight().fetch_add(1);
            try
            {
                // The lambda holds snapshots only (PlayerTravelInfo, a position): no Player or world object off this thread.
                GatherSearchMemory memory;
                std::copy(std::begin(ai->emptyGatherSpots_), std::end(ai->emptyGatherSpots_), memory.emptySpots.begin());
                std::copy(std::begin(ai->errandParks_), std::end(ai->errandParks_), memory.errandParks.begin());
                std::copy(std::begin(ai->deathAvoidSpots_), std::end(ai->deathAvoidSpots_), memory.deathSpots.begin());
                memory.refused = slot.refused;
                // The pick's hostile-town check applies to masterless bots with AvoidHostileTowns (as in the chooser);
                // its answer depends only on the team and faction template, copied here.
                memory.avoidHostileTowns = sPlayerbotAIConfig.avoidHostileTowns && !ai->HasRealPlayerMaster();
                memory.team = bot->GetTeam();
                FactionTemplateEntry const* faction = bot->GetFactionTemplateEntry();
                memory.factionTemplateId = faction ? faction->ID : 0;
                std::sort(memory.refused.begin(), memory.refused.end(), std::less<>());
                memory.loadedGrids = LoadedGridsAround(bot, window);
                memory.nowMs = WorldTimer::getMSTime();
                memory.sightYd = sPlayerbotAIConfig.sightDistance;
                slot.pending = std::async(std::launch::async,
                    [info = ai::PlayerTravelInfo(bot), center = ai::WorldPosition(bot), purpose, window, memory]()
                    {
                        struct Done { ~Done() { GatherProbesInFlight().fetch_sub(1); } } done;
                        return GatherNodeSearch(center, info, purpose, window, memory);
                    });
            }
            catch (std::exception const&)
            {
                GatherProbesInFlight().fetch_sub(1);   // no thread: ask again on a later tick
            }
            facts.nodeInReach = slot.answer;
            NoteGatherNeed(slot, bot, facts, std::string("answer=") + (slot.answer ? "yes" : "no") + " step=search-started",
                false);
            break;
        }
        case ProbeStep::UseAnswer:
        case ProbeStep::Defer:
            facts.nodeInReach = slot.answer;
            // A bot waiting for a search slot says so once (kGatherProbeBudget searches over all bots); a bot in the
            // post-dropped-result backoff is not waiting for the shared budget.
            if (!slot.pending.valid() && !slot.answeredMs && !backoffActive)
                NoteGatherNeed(slot, bot, facts, "answer=no step=waiting-for-a-search-slot", false);
            break;
    }
    guard.unlock();
    return GatherTripNeeded(facts);
}

ai::PartitionedTravelList GatherCandidates(Player const* bot, uint32 purpose)
{
    // The chooser's gather request takes the probe's own collected result: no second search, on any thread (review of
    // 4eba29dd5, high). Only while the answer is yes and the result still belongs to this place, session and time.
    if (!bot)
        return {};
    long long const nowMs = SteadyMs();
    std::lock_guard<std::mutex> guard(GatherProbeLock());
    auto const it = GatherProbeSlots().find({ bot->GetGUID().GetCounter(), purpose });
    if (it == GatherProbeSlots().end() || !it->second.answer ||
        !OriginStillHolds(bot, it->second.origin, it->second.requestedMs, nowMs))
        return {};
    return it->second.candidates;
}

void ForgetGatherProbes(uint64_t botGuidCounter)
{
    std::lock_guard<std::mutex> guard(GatherProbeLock());
    auto& slots = GatherProbeSlots();
    for (uint32_t purpose : { kGatherMiningPurpose, kGatherHerbalismPurpose })
    {
        auto const it = slots.find({ botGuidCounter, purpose });
        if (it == slots.end())
            continue;
        if (it->second.pending.valid() && !FutureDone(it->second.pending))
            GatherProbeOrphans().push_back(std::move(it->second.pending));   // never wait here: the sweep drops it once done
        slots.erase(it);
    }
}

void DrainGatherProbes()
{
    std::vector<std::future<GatherSearchResult>> running;
    {
        std::lock_guard<std::mutex> guard(GatherProbeLock());
        for (auto& [key, slot] : GatherProbeSlots())
            if (slot.pending.valid())
                running.push_back(std::move(slot.pending));
        for (auto& orphan : GatherProbeOrphans())
            if (orphan.valid())
                running.push_back(std::move(orphan));
        GatherProbeSlots().clear();
        GatherProbeOrphans().clear();
    }
    for (auto& f : running)
        f.wait();   // shutdown only: the searches end before TravelMgr goes
}

bool NamedPurposeNeeded(PlayerbotAI* ai, Player* bot, std::string const& qualifier, ai::TravelProbeCache& reachProbe)
{
    if (!ai || !bot)
        return false;

    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    bool const freeBot = sRandomBotFacade.IsFreeBot(bot);
    bool const realPlayerMaster = ai->HasRealPlayerMaster();
    bool const autonomousAlt = tbhost::altbots::IsAutonomous(bot->GetGUID());

    if (qualifier == "city")
    {
        if (!freeBot || realPlayerMaster)
            return false;

        // The capital's business is the auction house: stock worth listing, or the organic shopping trip. The seller
        // leg has no phase gate of its own; the buyer leg does (AhBuyerTripNeeded) and the city errand shares the
        // first 20 minutes of the hour, as on the Turtle side.
        uint32_t const rpgPhase = ai->GetFixedBotNumber(BotTypeNumber::RPG_PHASE_NUMBER, ai::kBuyerTripPhaseMax, 1);
        bool const auctionBusiness = tbhost::ah::IsWorldAuctionEnabled() &&
            (tbhost::errands::AhSellableItemCount(bot) > 0 ||
             (ai::BuyerTripPhaseOpen(rpgPhase) && ai::AhBuyerTripNeeded(ai)));

        return ai::travel_errand::CityTripAllowed(bot->GetLevel(), autonomousAlt,
            ai::WorldPosition(bot).isOverworld(), ManualBool(context, "is travel refresh"), auctionBusiness, rpgPhase);
    }

    if (qualifier == "guild meeting")
    {
        if (!bot->GetGuildId())
            return false;
        Guild* guild = sGuildMgr->GetGuildById(bot->GetGuildId());
        if (!guild)
            return false;

        std::string location;
        uint32_t startMinute = 0, endMinute = 0;
        if (!ai::travel_errand::ParseGuildMeetingMotd(guild->GetMOTD(), location, startMinute, endMinute))
            return false;

        time_t const now = time(nullptr);
        tm local = {};
#if defined(_WIN32)
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        return ai::travel_errand::MeetingWindowOpen(uint32_t(local.tm_hour * 60 + local.tm_min), startMinute, endMinute);
    }

    if (qualifier == "mount")
    {
        return ai::travel_errand::MountVendorTripAllowed(freeBot, realPlayerMaster, autonomousAlt,
            TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()),
            mountshop::NeedsAffordableMount(bot), !MountVendorEntries(bot).empty());
    }

    if (qualifier.compare(0, 7, "trainer") != 0)
        return false;

    TrainerType trainerType = TRAINER_TYPE_CLASS;
    if (qualifier == "trainer mount")
        trainerType = TRAINER_TYPE_MOUNTS;
    else if (qualifier == "trainer trade")
        trainerType = TRAINER_TYPE_TRADESKILLS;
    else if (qualifier == "trainer pet")
        trainerType = TRAINER_TYPE_PETS;
    else if (qualifier != "trainer class")
        return false;

    bool const parked = ManualTime(context, "no travel purpose until::" + qualifier) > time(nullptr);
    if (trainerType != TRAINER_TYPE_CLASS)
    {
        if (!ai::travel_errand::TrainerTripAllowed(freeBot, realPlayerMaster, parked, autonomousAlt, false))
            return false;

        // A riding trip only exists while the bot still needs its riding skill; the mount itself is the "mount" errand.
        if (trainerType == TRAINER_TYPE_MOUNTS && mountshop::NeedOf(bot) != mountshop::Need::TrainRiding)
            return false;
        // Pet abilities train the hunter's own pet, so a bot without one has nothing to learn there.
        if (trainerType == TRAINER_TYPE_PETS && (bot->GetClass() != CLASS_HUNTER || !bot->GetPet()))
            return false;

        std::vector<int32_t> const entries =
            AvailableTrainerEntries(bot, trainerType, TrainerTripSpendable(ai, trainerType));
        return AnyActiveTrainerInReach(bot, entries, TrainerTripWindow(bot, ai, trainerType), reachProbe);
    }

    TrainerTripFacts facts;
    facts.freeBot = sRandomBotFacade.IsFreeBot(bot);
    facts.realPlayerMaster = ai->HasRealPlayerMaster();

    // The park TrainerAction sets after a visit that taught nothing or could not pay (10 minutes, or until a level-up).
    if (ai::AiObjectContext* context = ai->GetAiObjectContext())
        if (ai::Value<time_t>* park = context->GetValue<time_t>("manual time", "no travel purpose until::" + qualifier))
            facts.parked = park->Get() > time(nullptr);

    if (!facts.freeBot || facts.realPlayerMaster || facts.parked)
        return false;

    // The cheapest learnable rank against the money the visit may spend (TrainerAction::Learn checks the same
    // TrainerSpendableMoney, `free money for::spells`), not the whole purse.
    ForEachLearnableClassSpell(bot, [&](ClassRow const& row) { FoldTrainerRow(facts, ReadRow(bot, row)); });
    facts.spendable = ai::TrainerSpendableMoney(ai, TRAINER_TYPE_CLASS);
    if (!TrainerTripWorthProbing(facts))
        return false;

    // Reach, as the Turtle need asked (activeTrainerProbe): an active trainer of the payable ones that the chooser's own
    // search (ClassTrainerSearch: the same window, partitions and IsLocationLevelValid area rule) returns from here.
    // Without it a bot far from its trainers, or near one in an area rated above its level (a capital at 10, a starter
    // zone at 6-8 for a level 5-9 bot), asked, found nothing and parked a minute, every minute. Kept for
    // TravelProbeCache::kTtlSec.
    std::vector<int32_t> const entries = AvailableClassTrainers(bot, facts.spendable);
    float const window = ai::ClassTrainerRequestMaxDistance(facts.freeBot && !facts.realPlayerMaster, bot->GetLevel(),
        LearnableClassSpells(bot), 10000.0f);
    facts.trainerInReach = !entries.empty() && reachProbe.Get([&]()
    {
        ai::PlayerTravelInfo const info(bot);
        ai::PartitionedTravelList const found = ClassTrainerSearch(ai::WorldPosition(bot), info,
            std::vector<int32>(entries.begin(), entries.end()), window);
        std::vector<ai::TravelPoint const*> ordered;
        for (auto const& [partition, points] : found)
            for (ai::TravelPoint const& point : points)
                ordered.push_back(&point);
        return TrainerReachProbe(ordered,
            [&](ai::TravelPoint const* point)
            {
                ai::TravelDestination* trainer = std::get<0>(*point);
                return trainer && trainer->IsActive(bot, info);
            },
            [&](ai::TravelPoint const* point)
            {
                char const* reason = ClassTrainerPointRejection(ai, bot, std::get<0>(*point), std::get<1>(*point), true);
                if (!reason)
                    return TrainerPointVerdict::Accept;
                return reason == kTrainerRouteCold ? TrainerPointVerdict::Cold : TrainerPointVerdict::Reject;
            });
    });
    return TrainerTripNeeded(facts);
}

} // namespace travel
} // namespace tbhost
