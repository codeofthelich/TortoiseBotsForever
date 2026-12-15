// Commander port, package P4: the map layers and the live position report (see TbCmdFeeds.h and forever/docs/CMD-P4-NOTES.md).
//
// The collectors are the Turtle ones (T commands/Commander.cpp:15653-16636, :17052-17123) rewritten against what ForeverCore holds: the hostiles near the
// lead come from one grid sweep (the Turtle build read the bots' perception cache), the objects from one world-object sweep, the bosses from a spawn
// cache built once over the creature spawn data and read by spawn id. Everything is a field read on units the core already has; nothing here scans the
// world or the database per tick, and the two clocks (the collector's 2 s cycle and the position clock) are the only entry points.
#include "host/TbCoreGlue.h"
#include "host/cmd/TbCmdFeeds.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "host/TbAddonChannel.h"
#include "host/TbUnitHelpers.h"
#include "host/TbValueHelpers.h"
#include "dash/TbDashLink.h"
#include "host/TbH3.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/run/TbRun.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/strategy/Value.h"

#include "runtime/RemoteCommanderView.h"

#include "Config.h"
#include "Creature.h"
#include "CreatureData.h"
#include "GameObject.h"
#include "GameTime.h"
#include "GridNotifiers.h"
#include "CellImpl.h"
#include "InstanceScript.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "Player.h"
#include "Spell.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "TemporarySummon.h"
#include "ThreatManager.h"
#include "TypeContainerVisitor.h"
#include "Unit.h"
#include "Util.h"

#include "runtime/BossWindowSignal.h"
#include "runtime/ReadyCheckPolicy.h"
#include "runtime/SpellShape.h"

#include "ai/playerbot/DungeonPlanMgr.h"
#include "ai/playerbot/DungeonPlanPolicy.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <list>
#include <map>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace cmd
{
namespace
{
namespace CT = ::TortoiseBots::CommanderTelemetry;
namespace FD = ::TortoiseBots::cmd::feeds;
namespace RC = ::TortoiseBots::ReadyCheck;
namespace BW = ::TortoiseBots::BossWindow;
namespace SS = ::TortoiseBots::SpellShape;
namespace DashLink = ::TortoiseBots::DashRuns::link;
namespace CV = ::TortoiseBots::RemoteCommander::View;

constexpr uint32 kCostLogMs = 60000;

// The 64-bit id the wire carries for a unit or object (the Turtle raw guid's place): the guid's type over its counter (FD::WireId), so a Creature, a
// Pet or Vehicle and a Player holding the same counter never share an id. It is opaque to the dashboard and to the addon; an order names a unit by
// it exactly as it names it by the 32-hex guid (ResolveWireUnit), so what a frame shows can be ordered as shown.
uint64 RawOf(ObjectGuid guid)
{
    return FD::WireId(uint32(guid.GetHigh()), uint64(guid.GetCounter()));
}

uint32 Ctr(ObjectGuid guid)
{
    return uint32(guid.GetCounter());
}

ObjectGuid PlayerGuid(uint64 counter)
{
    return ObjectGuid::Create<HighGuid::Player>(counter);
}

Player* InWorld(ObjectGuid guid)
{
    Player* player = ObjectAccessor::FindPlayer(guid);
    return player && player->IsInWorld() ? player : nullptr;
}

// The unit of a map whose guid wears `id`: the store's creatures (a vehicle is one) and pets. The caller's own map keeps it exact; a guid that
// left the world is not in the store.
struct WireUnitVisit
{
    explicit WireUnitVisit(uint64_t id) : id(id) { }

    template <class T>
    void Visit(std::unordered_map<ObjectGuid, T*> const& objects)
    {
        if constexpr (std::is_base_of_v<Unit, T>)
        {
            if (!found.IsEmpty())
                return;
            for (auto const& entry : objects)
            {
                if (RawOf(entry.first) != id)
                    continue;
                found = entry.first;
                return;
            }
        }
    }

    uint64_t id;
    ObjectGuid found;
};

std::string SpellNameOf(SpellInfo const* info)
{
    if (!info)
        return std::string();
    char const* name = (*info->SpellName)[sWorld->GetDefaultDbcLocale()];
    return name ? std::string(name) : std::string();
}

char DispelLetter(uint32 dispel)
{
    switch (dispel)
    {
        case DISPEL_MAGIC: return 'm';
        case DISPEL_CURSE: return 'c';
        case DISPEL_DISEASE: return 'd';
        case DISPEL_POISON: return 'p';
        default: return 0;
    }
}

// One aura as the telemetry selectors read it, from an applied aura (ForeverCore keeps one application per aura; the Turtle holder is its base).
CT::AuraRead AuraReadOf(AuraApplication const* app)
{
    CT::AuraRead read;
    if (!app || !app->GetBase())
        return read;
    Aura const* aura = app->GetBase();
    SpellInfo const* proto = aura->GetSpellInfo();
    if (!proto)
        return read;
    read.aura.id = proto->Id;
    read.aura.name = SpellNameOf(proto);
    read.aura.stacks = aura->GetStackAmount();
    int32 const left = aura->GetDuration();
    read.aura.leftMs = left > 0 ? uint32(left) : 0;
    read.aura.dispelType = DispelLetter(proto->Dispel);
    read.passive = aura->IsPassive();
    read.negative = !app->IsPositive();
    read.aura.spreading = read.negative && read.aura.dispelType != 0 && PlayerbotAI::IsSpreadingAura(proto);
    return read;
}

std::vector<CT::AuraRead> ReadsOf(Unit const* unit)
{
    std::vector<CT::AuraRead> reads;
    for (auto const& entry : unit->GetAppliedAuras())
        if (AuraApplication const* app = entry.second)
            reads.push_back(AuraReadOf(app));
    return reads;
}

// The facing and the cast a boss or elite is running (the dashboard's overlay row). A breath cast triggered never shows as the current spell, so a
// boss in a breath window reports the breath from the committed rows (runtime/BossWindowSignal.h) the way the Turtle collector did. Read from what
// the unit already holds: no scan.
struct BreathClock
{
    BW::Countdowns windows;
};

BreathClock& Breath()
{
    static BreathClock clock;
    return clock;
}

void FillBreathWindow(Unit* unit, BW::Key const& key, CT::MobInfo& mob)
{
    BW::Facts facts;
    facts.map = unit->GetMapId();
    facts.entry = unit->GetEntry();
    facts.x = unit->GetPositionX();
    facts.y = unit->GetPositionY();
    facts.stopped = unit->IsStopped();
    facts.hasTarget = !unit->GetTarget().IsEmpty();
    BW::BreathPoint const* point = BW::OpenPoint(facts, [unit](uint32 aura) { return unit->HasAura(aura); });
    if (!point)
    {
        Breath().windows.Forget(key);
        return;
    }
    uint32 leftMs = 0;
    if (!Breath().windows.Left(key, WorldTimer::getMSTime(), point->windowMs, leftMs))
        return;
    mob.cast = SpellNameOf(sSpellMgr->GetSpellInfo(point->spell, DIFFICULTY_NONE));
    mob.castId = point->spell;
    mob.castLeftMs = leftMs;
    mob.castTotalMs = point->windowMs;
    mob.channel = false;
    mob.castTarget = 0;
    if (SS::Shape const* shape = SS::For(mob.castId))
    {
        mob.hasShape = true;
        mob.shape = *shape;
    }
}

void FillMobFacingAndCast(Unit* unit, CT::MobInfo& mob)
{
    mob.hasO = true;
    mob.o = unit->GetOrientation();
    BW::Key const windowKey{ unit->GetMapId(), unit->GetInstanceId(), RawOf(unit->GetGUID()) };
    for (CurrentSpellTypes type : { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL })
    {
        Spell* spell = unit->GetCurrentSpell(type);
        if (!spell || !spell->GetSpellInfo())
            continue;
        Breath().windows.Forget(windowKey);
        mob.castId = spell->GetSpellInfo()->Id;
        mob.castLeftMs = uint32(std::max(0, spell->GetRemainingCastTime()));
        mob.channel = type == CURRENT_CHANNELED_SPELL;
        mob.castTotalMs = mob.channel ? uint32(std::max(0, spell->GetSpellInfo()->GetDuration())) : uint32(std::max(0, spell->GetCastTime()));
        mob.castTarget = RawOf(spell->m_targets.GetUnitTargetGUID());
        if (SS::Shape const* shape = SS::For(mob.castId))
        {
            mob.hasShape = true;
            mob.shape = *shape;
        }
        return;
    }
    FillBreathWindow(unit, windowKey, mob);
}

char GoKindLetter(GameobjectTypes type)
{
    switch (type)
    {
        case GAMEOBJECT_TYPE_DOOR: return FD::ObjectTypeLetter(FD::GoKind::Door);
        case GAMEOBJECT_TYPE_CHEST: return FD::ObjectTypeLetter(FD::GoKind::Chest);
        case GAMEOBJECT_TYPE_BUTTON: return FD::ObjectTypeLetter(FD::GoKind::Button);
        case GAMEOBJECT_TYPE_GOOBER: return FD::ObjectTypeLetter(FD::GoKind::Goober);
        case GAMEOBJECT_TYPE_RITUAL: return FD::ObjectTypeLetter(FD::GoKind::Ritual);
        default: return 0;   // a kind the dashboard does not draw: not listed
    }
}

// ---- the boss spawn cache: one pass over the core's creature spawn data (the Turtle build made the same pass at startup) ----
struct BossCache
{
    bool built = false;
    uint64 generation = 0;    // the plan table generation it was built from (a reload rebuilds it once)
    uint32 buildMs = 0;
    std::unordered_map<uint32, std::vector<CT::BossEntrySpawns>> byMap;
};

BossCache& Bosses()
{
    static BossCache cache;
    return cache;
}

CT::BossKillLatch& BossKills()
{
    static CT::BossKillLatch kills;
    return kills;
}

void BuildBossCache()
{
    BossCache& cache = Bosses();
    ai::DungeonPlanTable const& plans = ai::GetDungeonPlans();
    if (!plans.Sealed())
        return;
    auto const started = std::chrono::steady_clock::now();
    cache.byMap.clear();
    std::unordered_map<uint32, std::vector<ai::PlanStep const*>> planSteps;
    std::unordered_map<uint64, size_t> planOrder;   // (map, entry) -> position among its map's plan boss steps
    for (ai::DungeonPlan const* plan : plans.All())
        for (ai::PlanStep const& step : plan->steps)
            if (step.kind == ai::PlanStepKind::Boss && step.entry)
            {
                uint64 const key = (uint64(plan->map) << 32) | step.entry;
                if (planOrder.emplace(key, planSteps[plan->map].size()).second)
                    planSteps[plan->map].push_back(&step);
            }
    std::unordered_map<uint32, std::vector<CT::BossSpawnRow>> rowsByMap;
    std::unordered_set<uint64> spawned;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        uint32 const entry = data.id;
        if (!entry)
            continue;
        CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(entry);
        uint64 const key = (uint64(data.mapId) << 32) | entry;
        bool const boss = plans.IsBossEntry(data.mapId, entry) || (info && (info->flags_extra & CREATURE_FLAG_EXTRA_INSTANCE_BIND));
        if (!boss)
            continue;
        CT::BossSpawnRow row;
        row.dbGuid = uint32(spawnId);
        row.info.entry = entry;
        row.info.name = info ? info->Name : std::string();
        row.info.x = data.spawnPoint.GetPositionX();
        row.info.y = data.spawnPoint.GetPositionY();
        row.info.inPlan = planOrder.count(key) != 0;
        rowsByMap[data.mapId].push_back(std::move(row));
        spawned.insert(key);
    }
    // A plan boss with no spawn row (summoned or scripted) still belongs to the roster, at the step's place.
    for (auto& [map, steps] : planSteps)
    {
        std::vector<CT::BossSpawnRow>& rows = rowsByMap[map];
        for (ai::PlanStep const* step : steps)
        {
            if (spawned.count((uint64(map) << 32) | step->entry))
                continue;
            CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(step->entry);
            CT::BossSpawnRow row;
            row.info.entry = step->entry;
            row.info.name = info ? info->Name : std::string();
            row.info.x = step->x;
            row.info.y = step->y;
            row.info.inPlan = true;
            rows.push_back(std::move(row));
        }
    }
    uint32 overCap = 0;
    for (auto& [map, rows] : rowsByMap)
    {
        uint32 const m = map;
        auto const rank = [&](CT::BossSpawnRow const& r)
        {
            auto const it = planOrder.find((uint64(m) << 32) | r.info.entry);
            return it == planOrder.end() ? planOrder.size() + 1 : it->second;
        };
        std::stable_sort(rows.begin(), rows.end(), [&](CT::BossSpawnRow const& a, CT::BossSpawnRow const& b)
        {
            size_t const ra = rank(a), rb = rank(b);
            return ra != rb ? ra < rb : a.dbGuid < b.dbGuid;
        });
        std::vector<CT::BossEntrySpawns>& roster = cache.byMap[m];
        roster = CT::GroupBossSpawns(rows);
        if (roster.size() > CT::kMaxBossesPerBinding)
        {
            ++overCap;
            sLog.outString("TortoiseBots: boss roster of map %u has %u bosses, over the %u a binding may send: its list is never sent",
                m, uint32(roster.size()), uint32(CT::kMaxBossesPerBinding));
        }
    }
    cache.built = true;
    cache.generation = ai::DungeonPlanTableGeneration().load(std::memory_order_acquire);
    cache.buildMs = uint32(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
    sLog.outString("TortoiseBots: commander boss spawn cache built in %u ms for %u maps%s", cache.buildMs, uint32(cache.byMap.size()),
        overCap ? " (some rosters over the per-binding cap)" : "");
}

std::vector<CT::BossEntrySpawns> const* BossRoster(uint32 mapId)
{
    BossCache const& cache = Bosses();
    if (!cache.built)
        return nullptr;
    auto const it = cache.byMap.find(mapId);
    return it == cache.byMap.end() ? nullptr : &it->second;
}

// ---- the collector's own state ----
struct WatchedBinding
{
    std::string commander;         // the name the COMMANDERS datagram of the last report carried (the position report files it the same way)
    uint32 leadGuid = 0;
    std::vector<uint32> bots;      // guid counters, the lead first
    std::vector<ObjectGuid> mobs;  // the units of the last full report (guids, never pointers), resolved by the position clock
    std::vector<ObjectGuid> owned; // the owned units of the last full report, resolved by the position clock
    bool combat = false;
};

struct State
{
    bool enabled = true;
    float mobRange = FD::kDefaultMobRange;
    float objectRange = FD::kDefaultObjectRange;
    uint32 posMs = FD::kDefaultPosMs;
    uint32 sincePosMs = 0;
    size_t posStart = 0;
    std::unordered_map<uint32, WatchedBinding> watched;   // by commander guid counter
    struct Ready
    {
        uint32 atMs = 0;
        uint32 keySpellsAtMs = 0;
        std::vector<uint32> keySpells;
        uint32 buffs = 0;
        uint32 cons = 0;
        uint8 cdReady = 0;
        uint8 cdKnown = 0;
        uint32 cdLongestS = 0;
    };
    std::unordered_map<uint64, Ready> ready;
    uint64 fillCycles = 0, fillSumUs = 0, posCycles = 0, posSumUs = 0;
    uint32 fillMaxUs = 0, posMaxUs = 0;
    uint32 logMs = 0;
};

State& Get()
{
    static State state;
    return state;
}

void ApplyReady(State::Ready const& entry, CT::BotExtra& extra)
{
    extra.hasReady = true;
    extra.readyBuffs = entry.buffs;
    extra.readyCons = entry.cons;
    extra.cdReady = entry.cdReady;
    extra.cdKnown = entry.cdKnown;
    extra.cdLongestS = entry.cdLongestS;
}

void ReadReadyAuras(Player* bot, State::Ready& entry)
{
    std::vector<RC::AuraFact> facts;
    for (auto const& applied : bot->GetAppliedAuras())
    {
        AuraApplication const* app = applied.second;
        Aura const* holder = app ? app->GetBase() : nullptr;
        SpellInfo const* proto = holder ? holder->GetSpellInfo() : nullptr;
        if (!holder || !proto || holder->IsPassive())
            continue;
        bool const positive = app->IsPositive();
        bool const fromPlayer = holder->GetCasterGUID().IsPlayer();
        for (SpellEffectInfo const& effect : proto->GetEffects())
        {
            if (effect.ApplyAuraName == SPELL_AURA_NONE)
                continue;
            RC::AuraFact fact;
            fact.auraType = uint32(effect.ApplyAuraName);
            fact.misc = effect.MiscValue;
            fact.family = proto->SpellFamilyName;
            // The elixir mask (flask, elixir, well fed) is a Turtle SpellMgr table; ForeverCore has none, so a consumable is only recognised by its
            // potion family (RC::ConsumableBits) and the ready row under-reports consumables rather than inventing them.
            fact.elixirMask = 0;
            fact.positive = positive;
            fact.fromPlayer = fromPlayer;
            facts.push_back(fact);
        }
    }
    entry.buffs = RC::BuffBits(facts);
    entry.cons = RC::ConsumableBits(facts);
}

void ReadReadyKeySpells(Player* bot, State::Ready& entry)
{
    std::vector<RC::SpellCd> spells;
    for (auto const& known : bot->GetSpellMap())
    {
        if (known.second.state == PLAYERSPELL_REMOVED || known.second.disabled)
            continue;
        SpellInfo const* proto = sSpellMgr->GetSpellInfo(known.first, DIFFICULTY_NONE);
        if (!proto)
            continue;
        RC::SpellCd cd;
        cd.spell = known.first;
        cd.chainFirst = sSpellMgr->GetFirstSpellInChain(known.first);
        cd.recoveryMs = proto->RecoveryTime;
        cd.categoryRecoveryMs = proto->CategoryRecoveryTime;
        cd.passive = proto->IsPassive();
        cd.family = proto->SpellFamilyName;
        spells.push_back(cd);
    }
    entry.keySpells = RC::KeySpells(spells);
}

void ReadReadyCooldowns(Player* bot, State::Ready& entry)
{
    uint8 ready = 0;
    uint8 known = 0;
    uint32 longest = 0;
    for (uint32 spell : entry.keySpells)
    {
        ++known;
        SpellInfo const* proto = sSpellMgr->GetSpellInfo(spell, DIFFICULTY_NONE);
        if (!proto)
            continue;
        if (bot->GetSpellHistory()->HasCooldown(proto))
        {
            int64 const leftMs = bot->GetSpellHistory()->GetRemainingCooldown(proto).count();
            longest = std::max(longest, FD::RemainingSeconds(leftMs));
        }
        else
            ++ready;
    }
    entry.cdReady = ready;
    entry.cdKnown = known;
    entry.cdLongestS = longest;
}

// The ready check's facts, read out of combat: the auras and the cooldown state every RC::kReadyRefreshMs, which spells are key cooldowns every
// RC::kKeySpellsRefreshMs. In combat the cached values ride as they are (a fight costs no aura or spell read).
void ReadReadyFacts(Player* bot, CT::BotExtra& extra, uint32 nowMs)
{
    State& s = Get();
    uint64 const raw = RawOf(bot->GetGUID());
    auto it = s.ready.find(raw);
    if (bot->IsInCombat())
    {
        if (it != s.ready.end())
            ApplyReady(it->second, extra);
        return;
    }
    bool const fresh = it == s.ready.end();
    if (fresh)
        it = s.ready.emplace(raw, State::Ready()).first;
    State::Ready& entry = it->second;
    if (fresh || nowMs - entry.atMs >= RC::kReadyRefreshMs)
    {
        ReadReadyAuras(bot, entry);
        if (fresh || nowMs - entry.keySpellsAtMs >= RC::kKeySpellsRefreshMs)
        {
            ReadReadyKeySpells(bot, entry);
            entry.keySpellsAtMs = nowMs;
        }
        ReadReadyCooldowns(bot, entry);
        entry.atMs = nowMs;
    }
    ApplyReady(entry, extra);
}

// The boss debuffs one bot carries and whether it is charmed: the negative auras from outside its own group. `memberLow` is the binding's own bots
// and commander plus its own group, all by low guid.
void FillBotDebuffs(Player* bot, CT::BotExtra& extra, std::unordered_set<uint32> const& bindingLow)
{
    std::unordered_set<uint32> memberLow = bindingLow;
    memberLow.insert(Ctr(bot->GetGUID()));
    if (Group* group = bot->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            memberLow.insert(Ctr(slot.guid));
    std::vector<CT::AuraRead> reads;
    for (auto const& entry : bot->GetAppliedAuras())
    {
        AuraApplication const* app = entry.second;
        Aura const* holder = app ? app->GetBase() : nullptr;
        if (!holder || holder->IsPassive())
            continue;
        ObjectGuid const caster = holder->GetCasterGUID();
        if (!CT::IsBossDebuff(!app->IsPositive(), caster.IsCreature(), Ctr(caster), memberLow))
            continue;
        CT::AuraRead read = AuraReadOf(app);
        read.hostileCaster = true;
        reads.push_back(std::move(read));
    }
    extra.debuffs = CT::SelectBotDebuffs(reads);
    extra.mc = bot->IsCharmed();
}

bool OwnedByMember(Unit* unit, ObjectGuid memberGuid)
{
    if (!unit)
        return false;
    if (unit->GetOwnerGUID() == memberGuid || unit->GetCharmerOrOwnerGUID() == memberGuid)
        return true;
    if (TempSummon* summon = unit->ToTempSummon())
        return summon->GetSummonerGUID() == memberGuid;
    return false;
}

// One hostile near the lead as the card's mob row, or null when the sweep's unit left the world meanwhile.
bool FillMob(Player* lead, Unit* unit, CT::MobInfo& mob)
{
    if (!unit || !unit->IsInWorld())
        return false;
    mob.id = RawOf(unit->GetGUID());
    mob.entry = unit->GetEntry();
    mob.name = unit->GetName();
    mob.hpPct = uint32(unit->GetHealthPct());
    mob.hp = uint32(unit->GetHealth());
    mob.maxHp = uint32(unit->GetMaxHealth());
    mob.x = unit->GetPositionX();
    mob.y = unit->GetPositionY();
    mob.z = unit->GetPositionZ();
    if (Unit* victim = unit->GetVictim())
        mob.victim = RawOf(victim->GetGUID());
    mob.reaction = lead->IsHostileTo(unit) ? 'h' : lead->IsFriendlyTo(unit) ? 'f' : 'n';
    Creature* creature = unit->ToCreature();
    CreatureTemplate const* info = creature ? creature->GetCreatureTemplate() : nullptr;
    uint32 const rank = info ? uint32(info->Classification) : 0;
    bool const binds = info && (info->flags_extra & CREATURE_FLAG_EXTRA_INSTANCE_BIND);
    mob.kind = unit->IsCritter() ? 'k' : creature && creature->IsCivilian() ? 'v' : creature && creature->IsGuard() ? 'g'
        : (unit->HasUnitFlag(UNIT_FLAG_UNINTERACTIBLE) ? 'u' : 0);
    mob.level = unit->GetLevel();
    mob.rank = CT::RankKind(rank, binds, ai::DungeonPlanSnapshot()->IsBossEntry(unit->GetMapId(), mob.entry));
    mob.cc = CT::CcKind(unit->HasUnitState(UNIT_STATE_STUNNED), unit->HasUnitState(UNIT_STATE_CONFUSED),
        unit->HasUnitState(UNIT_STATE_FLEEING), unit->HasUnitState(UNIT_STATE_ROOT));
    if (Spell* spell = unit->GetCurrentSpell(CURRENT_GENERIC_SPELL))
        mob.cast = SpellNameOf(spell->GetSpellInfo());
    return true;
}

void FillMobState(Unit* unit, CT::MobInfo& mob)
{
    mob.auras = CT::SelectUnitAuras(ReadsOf(unit));
    Creature* creature = unit->ToCreature();
    std::vector<int32> immuneMasks;
    for (AuraEffect const* effect : unit->GetAuraEffectsByType(SPELL_AURA_SCHOOL_IMMUNITY))
        if (effect)
            immuneMasks.push_back(effect->GetMiscValue());
    uint32 const immuneMask = CT::FoldImmuneSchools(immuneMasks);
    mob.flags = CT::UnitFlags(unit->HasUnitFlag(UNIT_FLAG_UNINTERACTIBLE),
        unit->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE_2 | UNIT_FLAG_IMMUNE_TO_PC) || CT::ImmuneToAllSchools(immuneMask),
        unit->IsHovering() || unit->IsFlying(), unit->GetStandState() == UNIT_STAND_STATE_DEAD, creature && creature->IsInEvadeMode());
}

// The bosses of the lead's dungeon: the roster of its map with every known boss's state in the lead's own instance. A spawned boss reads its
// creature (alive, or a corpse, or the respawn time the map holds for the spawn); the instance script's encounter state (GetBossState's source)
// marks a boss the module cannot see alive as killed once its encounter is DONE.
void FillBosses(Player* lead, CT::BindingInfo& binding)
{
    Map* map = lead->GetMap();
    if (!map || !map->IsDungeon())
        return;
    std::vector<CT::BossEntrySpawns> const* roster = BossRoster(lead->GetMapId());
    if (!roster)
        return;   // the cache was not built: not reported, never an empty list that would read as "no bosses"
    binding.bossesReported = true;
    binding.bossesMap = lead->GetMapId();
    int64 const now = int64(time(nullptr));
    uint32 const instanceId = map->GetInstanceId();
    InstanceMap* instanceMap = map->ToInstanceMap();
    InstanceScript const* script = instanceMap ? instanceMap->GetInstanceScript() : nullptr;
    CT::BossKillLatch& kills = BossKills();
    kills.Expire(now);
    binding.bosses.clear();
    binding.bosses.reserve(roster->size());
    for (CT::BossEntrySpawns const& boss : *roster)
    {
        char state = 'u';
        bool encounterDone = false;
        for (uint32 dbGuid : boss.dbGuids)
        {
            Creature* creature = map->GetCreatureBySpawnId(dbGuid);
            int64 const respawnAt = int64(map->GetCreatureRespawnTime(dbGuid));
            state = CT::StrongerBossState(state, CT::BossSpawnState(creature != nullptr, creature && creature->IsAlive(), respawnAt, now));
            if (creature && script && !encounterDone)
                if (DungeonEncounterEntry const* encounter = script->GetBossDungeonEncounter(creature))
                    encounterDone = script->IsEncounterCompleted(encounter->ID);
        }
        binding.bosses.push_back(boss.info);
        binding.bosses.back().state = kills.Apply(instanceId, boss.info.entry, FD::BossState(state, encounterDone), now);
    }
}

// The pets, totems and other summons of the binding's members: field reads over each member's pet, controlled
// list and summon slots (O(members), no world scan), kept in the lead's map and capped per binding.
void FillOwned(Player* lead, CT::BindingInfo& binding, WatchedBinding& watch)
{
    Map* map = lead->GetMap();
    if (!map)
        return;
    binding.ownedReported = true;
    binding.owned.clear();
    watch.owned.clear();
    std::vector<Player*> members;
    std::unordered_set<uint32> seenMembers;
    auto addMember = [&](uint32 guidLow)
    {
        if (!guidLow || !seenMembers.insert(guidLow).second)
            return;
        if (Player* player = InWorld(PlayerGuid(guidLow)); player && player->GetMap() == map)
            members.push_back(player);
    };
    if (binding.commanderGuid)
        addMember(binding.commanderGuid);
    for (CT::BotInfo const& bot : binding.bots)
        addMember(uint32(bot.guid));
    for (Player* member : members)
    {
        if (binding.owned.size() >= CT::kMaxOwnedPerBinding)
            break;
        ObjectGuid const memberGuid = member->GetGUID();
        uint32 const owner = Ctr(memberGuid);
        auto addOwned = [&](Unit* unit, char kind)
        {
            if (!unit || !kind || binding.owned.size() >= CT::kMaxOwnedPerBinding)
                return;
            if (!unit->IsInWorld() || unit->GetMap() != map)
                return;
            uint64_t const id = RawOf(unit->GetGUID());
            for (CT::OwnedInfo const& existing : binding.owned)
                if (existing.id == id)
                    return;
            CT::OwnedInfo row;
            row.id = id;
            row.owner = owner;
            row.entry = unit->GetEntry();
            row.name = unit->GetName();
            row.kind = kind;
            row.hpPct = uint32(unit->GetHealthPct());
            row.x = unit->GetPositionX();
            row.y = unit->GetPositionY();
            row.z = unit->GetPositionZ();
            row.o = unit->GetOrientation();
            binding.owned.push_back(std::move(row));
            watch.owned.push_back(unit->GetGUID());
        };
        auto kindOf = [](Unit* unit)
        {
            return CT::OwnedKind(unit->IsPet(), unit->IsTotem(), unit->IsGuardian(), unit->IsSummon());
        };
        if (Pet* pet = member->GetPet())
            addOwned(pet, kindOf(pet));
        for (Unit* controlled : member->m_Controlled)
        {
            if (!controlled || !OwnedByMember(controlled, memberGuid))
                continue;
            if (char const kind = kindOf(controlled))
                addOwned(controlled, kind);
        }
        for (ObjectGuid const& slotGuid : member->m_SummonSlot)
        {
            if (slotGuid.IsEmpty())
                continue;
            Unit* summon = ObjectAccessor::GetUnit(*member, slotGuid);
            if (!summon || !OwnedByMember(summon, memberGuid))
                continue;
            if (char const kind = kindOf(summon))
                addOwned(summon, kind);
        }
    }
}

// The bounded grid visits. `Cell::VisitAllObjects` hands the visitor one grid manager per cell. The hostile visit takes at most FD::kMobVisitBound
// candidates (then every later manager call returns at once) and keeps the NEAREST kMobCap of them in a bounded max-heap, plus every boss; critters
// and neutrals that cannot be attacked are never candidates, so they neither burn the bound nor take a place. The object visit stops at its cap.
struct CappedUnitVisit
{
    CappedUnitVisit(Player* lead, float range, FD::NearestSelector<Unit*>& sweep, std::unordered_set<uint32> const& bossEntries)
        : lead(lead), range(range), sweep(sweep), bossEntries(bossEntries) { }

    template <class T>
    void Visit(GridRefManager<T>& manager)
    {
        if (stopped)
            return;
        if constexpr (std::is_base_of_v<Unit, T>)
            for (GridReference<T> const& ref : manager)
            {
                Unit* unit = ref.GetSource();
                // Every unit looked at counts against the bound, skipped or not: the work is bounded even when most units are filtered out.
                if (!sweep.Inspect())
                {
                    stopped = true;
                    return;
                }
                if (!unit->IsInWorld() || !unit->IsAlive() || !unit->InSamePhase(lead) || lead->IsFriendlyTo(unit)
                    || !lead->IsWithinDist(unit, range))
                    continue;
                bool const boss = unit->GetTypeId() == TYPEID_UNIT && bossEntries.count(unit->GetEntry());
                // A critter, or a neutral that cannot be attacked, is not a candidate (a boss always is: its state matters even when it is
                // not yet attackable).
                if (!boss && (unit->IsCritter() || (!lead->IsHostileTo(unit) && !lead->IsValidAttackTarget(unit))))
                    continue;
                float const dx = unit->GetPositionX() - lead->GetPositionX();
                float const dy = unit->GetPositionY() - lead->GetPositionY();
                if (!sweep.Offer(RawOf(unit->GetGUID()), dx * dx + dy * dy, unit, boss) || sweep.Exhausted())
                {
                    stopped = true;
                    return;
                }
            }
    }

    Player* lead;
    float range;
    FD::NearestSelector<Unit*>& sweep;
    std::unordered_set<uint32> const& bossEntries;
    bool stopped = false;
};

struct CappedObjectVisit
{
    CappedObjectVisit(Player* lead, float range, FD::Sweep<GameObject*>& sweep) : lead(lead), range(range), sweep(sweep) { }

    template <class T>
    void Visit(GridRefManager<T>& manager)
    {
        if (stopped)
            return;
        if constexpr (std::is_base_of_v<GameObject, T>)
            for (GridReference<T> const& ref : manager)
            {
                GameObject* go = ref.GetSource();
                // A kind the dashboard does not draw is not a candidate: it must not fill the cap and empty the list.
                if (!go->IsInWorld() || !GoKindLetter(go->GetGoType()) || !lead->IsWithinDist(go, range, false))
                    continue;
                float const dx = go->GetPositionX() - lead->GetPositionX();
                float const dy = go->GetPositionY() - lead->GetPositionY();
                if (!sweep.Offer(RawOf(go->GetGUID()), dx * dx + dy * dy, go) || sweep.Full())
                {
                    stopped = true;
                    return;
                }
            }
    }

    Player* lead;
    float range;
    FD::Sweep<GameObject*>& sweep;
    bool stopped = false;
};

void FillObjects(Player* lead, CT::BindingInfo& binding)
{
    Map* map = lead->GetMap();
    if (!map)
        return;
    FD::Sweep<GameObject*> sweep(FD::kObjectCap);
    CappedObjectVisit visit(lead, Get().objectRange, sweep);
    Cell::VisitGridObjects(lead, visit, Get().objectRange);
    std::vector<std::pair<FD::Near, GameObject*>> near = sweep.Take();
    binding.objectsReported = true;
    binding.objects.reserve(near.size());
    for (auto const& [row, go] : near)
    {
        CT::ObjectInfo info;
        info.id = row.id;
        info.entry = go->GetEntry();
        info.name = go->GetName();
        info.x = go->GetPositionX();
        info.y = go->GetPositionY();
        info.type = GoKindLetter(go->GetGoType());
        info.state = FD::ObjectState(go->GetGoState() == GO_STATE_ACTIVE, go->getLootState() == GO_READY);
        binding.objects.push_back(std::move(info));
    }
}

// One binding's map layers. `lead` is its lead bot in the world; `binding.bots` are its bound bots in the world (lead first).
void FillBinding(Player* lead, CT::BindingInfo& binding, uint32 nowMs, WatchedBinding& watch)
{
    Map* map = lead->GetMap();
    if (!map)
        return;
    // The hostiles near the lead: one bounded grid visit (at most FD::kMobVisitBound candidates), the nearest 24 kept (spec: 24 per binding per
    // cycle), the rows nearest first. The bosses of this map's roster are always rows: one the visit did not meet (past the bound, or in a grid
    // the visit stopped before) is resolved from its spawn id and added, so a boss is never the row a crowd of trash crowded out.
    std::vector<CT::BossEntrySpawns> const* roster = BossRoster(lead->GetMapId());
    std::unordered_set<uint32> bossEntries;
    if (roster)
        for (CT::BossEntrySpawns const& boss : *roster)
            bossEntries.insert(boss.info.entry);
    FD::NearestSelector<Unit*> sweep(FD::kMobCap, FD::kMobVisitBound);
    CappedUnitVisit visit(lead, Get().mobRange, sweep, bossEntries);
    Cell::VisitAllObjects(lead, visit, Get().mobRange);
    if (roster)
        for (CT::BossEntrySpawns const& boss : *roster)
            for (uint32 dbGuid : boss.dbGuids)
            {
                Creature* creature = map->GetCreatureBySpawnId(dbGuid);
                if (!creature || !creature->IsInWorld() || !creature->IsAlive() || !creature->InSamePhase(lead) || lead->IsFriendlyTo(creature)
                    || !lead->IsWithinDist(creature, Get().mobRange))
                    continue;
                float const dx = creature->GetPositionX() - lead->GetPositionX();
                float const dy = creature->GetPositionY() - lead->GetPositionY();
                sweep.AddBoss(RawOf(creature->GetGUID()), dx * dx + dy * dy, creature);
            }
    std::vector<std::pair<FD::Near, Unit*>> near = sweep.Take();
    binding.mobsReported = true;
    binding.mobsMap = lead->GetMapId();
    binding.mobs.clear();
    binding.mobs.reserve(near.size());
    watch.mobs.clear();
    for (auto const& [row, unit] : near)
    {
        CT::MobInfo mob;
        if (!FillMob(lead, unit, mob))
            continue;
        binding.mobs.push_back(std::move(mob));
        watch.mobs.push_back(unit->GetGUID());
    }
    // The overlay rows (facing, cast, shape, auras, flags): bosses first, then elites, at most the datagram's own overlay cap.
    size_t overlays = 0;
    for (char rank : { 'b', 'e' })
        for (CT::MobInfo& mob : binding.mobs)
        {
            if (overlays >= CT::kMaxMobOverlaysPerPayload)
                break;
            if (mob.rank != rank)
                continue;
            Unit* unit = nullptr;
            for (auto const& [row, kept] : near)
                if (row.id == mob.id)
                {
                    unit = kept;
                    break;
                }
            if (!unit)
                continue;
            FillMobFacingAndCast(unit, mob);
            FillMobState(unit, mob);
            ++overlays;
        }

    FillObjects(lead, binding);
    FillBosses(lead, binding);
    FillOwned(lead, binding, watch);

    // What each bound bot is doing: its state, cast and target (field reads), its crowd control, drink/food, the boss debuffs it carries and
    // the ready check (cached). The Turtle view snapshot's action verdict is not ported (the view is cut, D5), so `action` stays empty.
    std::unordered_set<uint32> bindingLow;
    bindingLow.reserve(binding.bots.size() + 1);
    for (CT::BotInfo const& bot : binding.bots)
        bindingLow.insert(bot.guid);
    bindingLow.insert(binding.commanderGuid);
    watch.bots.clear();
    watch.leadGuid = binding.bots.empty() ? 0 : uint32(binding.bots.front().guid);
    for (CT::BotInfo& bot : binding.bots)
    {
        watch.bots.push_back(uint32(bot.guid));
        Player* player = InWorld(PlayerGuid(bot.guid));
        if (!player)
            continue;
        bot.id = RawOf(player->GetGUID());
        ObjectGuid const target = player->GetTarget();
        bot.target = RawOf(target);
        CT::BotExtra& extra = bot.extra;
        bot.hasExtra = true;
        extra.id = bot.id;
        extra.state = !player->IsAlive() ? 'd' : player->IsInCombat() ? 'c' : 'n';
        for (CurrentSpellTypes type : { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL })
            if (Spell* spell = player->GetCurrentSpell(type))
            {
                SpellInfo const* info = spell->GetSpellInfo();
                extra.cast = SpellNameOf(info);
                extra.castId = info ? info->Id : 0;
                extra.castLeftMs = uint32(std::max(0, spell->GetRemainingCastTime()));
                extra.castTotalMs = type == CURRENT_CHANNELED_SPELL
                    ? uint32(std::max(0, info ? info->GetDuration() : 0)) : uint32(std::max(0, spell->GetCastTime()));
                extra.castChannel = type == CURRENT_CHANNELED_SPELL;
                extra.castTarget = RawOf(spell->m_targets.GetUnitTargetGUID());
                break;
            }
        extra.cc = CT::CcKind(player->HasUnitState(UNIT_STATE_STUNNED), player->HasUnitState(UNIT_STATE_CONFUSED),
            player->HasUnitState(UNIT_STATE_FLEEING), player->HasUnitState(UNIT_STATE_ROOT));
        extra.moving = IsMovingCompat(player);
        if (player->IsAlive() && !player->IsInCombat())
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player))
                extra.rest = ai->HasAura("drink", player) ? 'd' : ai->HasAura("food", player) ? 'e' : 0;
        if (!target.IsEmpty())
            if (Unit* unit = ObjectAccessor::GetUnit(*player, target))
                extra.targetName = unit->GetName();
        FillBotDebuffs(player, extra, bindingLow);
        ReadReadyFacts(player, extra, nowMs);
        if (player->IsInCombat())
            watch.combat = true;
    }
}

}

void FillRaidBotDetail(Player* bot, CT::BotExtra& extra, uint32 nowMs)
{
    if (!bot)
        return;
    ReadReadyFacts(bot, extra, nowMs);
    // The raid's own members are the friendly side, so an aura from a creature or from outside the group is a boss debuff.
    FillBotDebuffs(bot, extra, {});
}

void LoadFeeds()
{
    State& s = Get();
    s.enabled = sConfigMgr->GetBoolDefault("TortoiseBots.Commander.Feeds", true);
    s.mobRange = FD::ClampRange(float(sConfigMgr->GetIntDefault("TortoiseBots.Commander.MobRange", int32(FD::kDefaultMobRange))),
        FD::kDefaultMobRange);
    s.objectRange = FD::ClampRange(float(sConfigMgr->GetIntDefault("TortoiseBots.Commander.ObjectRange", int32(FD::kDefaultObjectRange))),
        FD::kDefaultObjectRange);
    s.posMs = FD::ClampPosMs(sConfigMgr->GetIntDefault("TortoiseBots.Commander.PosMs", int32(FD::kDefaultPosMs)));
    if (ai::GetDungeonPlans().Sealed() && !Bosses().built)
        BuildBossCache();
}

bool FeedsActive()
{
    State const& s = Get();
    return s.enabled && BotMgr::Instance().Enabled();
}

bool ResolveWireUnit(ObjectGuid anchor, uint64_t id, ObjectGuid& out)
{
    out = ObjectGuid::Empty;
    uint32 type = 0;
    uint64 counter = 0;
    if (!FD::ParseWireId(id, type, counter))
        return false;
    Player* lead = InWorld(anchor);
    Map* map = lead ? lead->GetMap() : nullptr;
    if (!map)
        return false;
    if (static_cast<HighGuid>(type) == HighGuid::Player)
    {
        for (MapReference const& reference : map->GetPlayers())
        {
            Player* player = reference.GetSource();
            if (!player || RawOf(player->GetGUID()) != id)
                continue;
            out = player->GetGUID();
            return true;
        }
        return false;
    }
    // Only a creature, vehicle or pet guid can name a unit the order judge takes; any other kind is not a unit and answers as unknown.
    if (type != uint32(HighGuid::Creature) && type != uint32(HighGuid::Vehicle) && type != uint32(HighGuid::Pet))
        return false;
    WireUnitVisit visit(id);
    TypeContainerVisitor<WireUnitVisit, MapStoredObjectTypesContainer> visitor(visit);
    visitor.Visit(map->GetObjectsStore());
    out = visit.found;
    return !out.IsEmpty();
}

void FillFeeds(std::vector<CT::BindingInfo>& out)
{
    State& s = Get();
    if (!FeedsActive())
    {
        // Feeds off (or the bots off): nothing stays watched or ready, so a later re-enable starts from nothing instead of sending stale bots.
        s.watched.clear();
        s.ready.clear();
        return;
    }
    // A plan reload (`.tb run reloadplans`) replaces the plan table: the boss roster is built again from the new rows, once, here rather than in
    // the reload command (that file belongs to another package).
    if (ai::GetDungeonPlans().Sealed() && ai::DungeonPlanTableGeneration().load(std::memory_order_acquire) != Bosses().generation)
        BuildBossCache();
    auto const started = std::chrono::steady_clock::now();
    uint32 const nowMs = GameTime::GetGameTimeMS();
    std::unordered_set<uint32> standing;
    for (CT::BindingInfo& binding : out)
    {
        Player* lead = nullptr;
        for (CT::BotInfo const& bot : binding.bots)
            if (bot.lead)
            {
                lead = InWorld(PlayerGuid(bot.guid));
                break;
            }
        if (!lead && !binding.bots.empty())
            lead = InWorld(PlayerGuid(binding.bots.front().guid));
        if (!lead)
            continue;   // no lead in the world: the layers stay unreported (null), never an empty list
        WatchedBinding& watch = s.watched[binding.commanderGuid];
        watch.commander = binding.commander;
        watch.combat = false;
        FillBinding(lead, binding, nowMs, watch);
        watch.leadGuid = Ctr(lead->GetGUID());
        standing.insert(binding.commanderGuid);
    }
    // What no longer stands is forgotten, also when the list is empty (the last binding was released): the position clock then has nothing to
    // send, so COMMANDER_POS never goes out with the stale bots and mobs of a binding that is gone.
    FD::KeepStanding(s.watched, standing);
    std::unordered_set<uint64> bots;
    for (CT::BindingInfo const& binding : out)
        for (CT::BotInfo const& bot : binding.bots)
            bots.insert(bot.id);
    FD::KeepStanding(s.ready, bots);
    if (out.empty())
        return;   // nothing was collected: not a fill cycle for the cost line

    uint32 const us = uint32(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
    ++s.fillCycles;
    s.fillSumUs += us;
    s.fillMaxUs = std::max(s.fillMaxUs, us);
}

void UpdateFeeds(uint32 diff)
{
    State& s = Get();
    if (!FeedsActive() || !DashLink::Active())
        return;
    s.sincePosMs += diff;
    s.logMs += diff;
    if (s.sincePosMs < s.posMs)
        return;
    s.sincePosMs = 0;
    if (s.watched.empty())
        return;
    auto const started = std::chrono::steady_clock::now();
    // The live positions of the bindings of this window: the bots of the last full report and the enemies it listed, resolved by guid on the
    // lead's map (a unit that left the report is simply gone; the next report brings new ones).
    std::vector<uint32> keys;
    keys.reserve(s.watched.size());
    for (auto const& entry : s.watched)
        keys.push_back(entry.first);
    std::sort(keys.begin(), keys.end());
    FD::PosWindow const window = FD::NextPosWindow(keys.size(), s.posStart, CT::kMaxPosBindings);
    s.posStart = window.next;
    int64 const tsMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    int64 const ts = int64(time(nullptr));
    for (size_t i = window.first; i < window.first + window.count; ++i)
    {
        WatchedBinding& watch = s.watched[keys[i]];
        Player* lead = watch.leadGuid ? InWorld(PlayerGuid(watch.leadGuid)) : nullptr;
        if (!lead)
            continue;
        CT::PosRef ref;
        ref.commander = watch.commander;   // the name the COMMANDERS report of the same binding carries (the daemon matches by it)
        ref.commanderGuid = keys[i];
        ref.combat = watch.combat;
        for (uint32 guid : watch.bots)
        {
            Player* bot = InWorld(PlayerGuid(guid));
            if (!bot)
                continue;
            CT::PosBot pos;
            pos.g = guid;
            pos.map = bot->GetMapId();
            pos.x = bot->GetPositionX();
            pos.y = bot->GetPositionY();
            pos.z = bot->GetPositionZ();
            pos.o = bot->GetOrientation();
            pos.alive = bot->IsAlive();
            pos.hp = pos.alive ? uint32(bot->GetHealth()) : 0;
            pos.maxHp = uint32(bot->GetMaxHealth());
            ref.bots.push_back(pos);
        }
        if (ref.bots.empty())
            continue;
        for (ObjectGuid guid : watch.mobs)
        {
            Unit* unit = ObjectAccessor::GetUnit(*lead, guid);
            if (!unit)
                continue;
            CT::PosMob mob;
            mob.id = RawOf(guid);
            mob.x = unit->GetPositionX();
            mob.y = unit->GetPositionY();
            mob.z = unit->GetPositionZ();
            mob.hpPct = uint32(unit->GetHealthPct());
            if (Unit* victim = unit->GetVictim())
                mob.victim = RawOf(victim->GetGUID());
            ref.mobs.push_back(mob);
        }
        for (ObjectGuid guid : watch.owned)
        {
            Unit* unit = ObjectAccessor::GetUnit(*lead, guid);
            if (!unit)
                continue;
            CT::PosOwned owned;
            owned.id = RawOf(guid);
            owned.x = unit->GetPositionX();
            owned.y = unit->GetPositionY();
            owned.z = unit->GetPositionZ();
            owned.o = unit->GetOrientation();
            owned.hpPct = uint32(unit->GetHealthPct());
            ref.owned.push_back(owned);
        }
        DashLink::Send(CT::BuildPosPayload(12, DashLink::Session(), DashLink::NextSeq(), ts, tsMs, ref));
    }
    uint32 const us = uint32(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
    ++s.posCycles;
    s.posSumUs += us;
    s.posMaxUs = std::max(s.posMaxUs, us);
    if (s.logMs >= kCostLogMs)
    {
        s.logMs = 0;
        sLog.outString("TortoiseBots: commander feeds 60s: %llu fill cycles, %llu us each on average, %u us at most; %llu position cycles, %llu us each, %u us at most",
            (unsigned long long)s.fillCycles, (unsigned long long)(s.fillCycles ? s.fillSumUs / s.fillCycles : 0), s.fillMaxUs,
            (unsigned long long)s.posCycles, (unsigned long long)(s.posCycles ? s.posSumUs / s.posCycles : 0), s.posMaxUs);
        s.fillCycles = s.fillSumUs = s.posCycles = s.posSumUs = 0;
        s.fillMaxUs = s.posMaxUs = 0;
    }
}

// ---- `.bot commander view on|off`: the TBM:VIEW perception feed (runtime/RemoteCommanderView.h) ----
//
// Every AiPlayerbot.RemoteCommanderViewMs a bound commander whose feed is on gets one frame, built from what the bound bots already hold:
// their unit fields, their cached "attackers" and "possible targets" lists (read only when already calculated: LazyGet never calculates
// here), the units attacking them, their victim and selection, and each hostile's own threat list. Nothing scans the world or the database,
// and no frame is built while no binding has the feed on.
namespace ViewFeed
{
struct Feed
{
    uint32 seq = 0;
    CV::Pacer pacer;
    CV::Frame frame;
    std::string scratch;
};

std::map<ObjectGuid, Feed>& Feeds()
{
    static std::map<ObjectGuid, Feed> feeds;
    return feeds;
}

CV::Snapshot& Snapshot()
{
    static CV::Snapshot snapshot;
    return snapshot;
}

uint32 CurrentSpellId(Unit* unit)
{
    for (CurrentSpellTypes type : { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL })
        if (Spell* spell = unit->GetCurrentSpell(type))
            if (SpellInfo const* info = spell->GetSpellInfo())
                return info->Id;
    return 0;
}

char StateLetter(PlayerbotAI* ai, Player* bot)
{
    if (!bot->IsAlive())
        return 'd';
    if (!ai)
        return 'n';
    switch (ai->GetState())
    {
        case BotState::BOT_STATE_COMBAT: return 'c';
        case BotState::BOT_STATE_DEAD: return 'd';
        case BotState::BOT_STATE_REACTION: return 'r';
        default: return 'n';
    }
}

// The short failure code of the party record (grammar: runtime/RemoteCommanderView.h) for the SpellCastResult the engine kept from the
// failed action's last cast check; nullptr when it has no code.
char const* FailReason(uint32 castFail)
{
    switch (static_cast<SpellCastResult>(castFail))
    {
        case SPELL_FAILED_NO_POWER: return "oom";
        case SPELL_FAILED_OUT_OF_RANGE:
        case SPELL_FAILED_TOO_CLOSE: return "range";
        case SPELL_FAILED_LINE_OF_SIGHT: return "los";
        case SPELL_FAILED_NOT_READY:
        case SPELL_FAILED_ITEM_NOT_READY: return "cd";
        case SPELL_FAILED_MOVING: return "moving";
        case SPELL_FAILED_SPELL_IN_PROGRESS: return "casting";
        case SPELL_FAILED_REAGENTS:
        case SPELL_FAILED_EQUIPPED_ITEM: return "no-item";
        case SPELL_FAILED_BAD_TARGETS:
        case SPELL_FAILED_BAD_IMPLICIT_TARGETS:
        case SPELL_FAILED_TARGETS_DEAD:
        case SPELL_FAILED_TARGET_ENEMY:
        case SPELL_FAILED_TARGET_FRIENDLY: return "no-target";
        default: return nullptr;
    }
}

// One of the bot's guid-list values, only when it already holds a calculated list; otherwise nothing (the bot calculates it on its own
// schedule).
void ReadCachedGuidList(PlayerbotAI* ai, char const* name, std::list<ObjectGuid>& out)
{
    out.clear();
    ai::AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context || !context->HasValue(name))
        return;
    auto* value = dynamic_cast<ai::CalculatedValue<std::list<ObjectGuid>>*>(context->GetValue<std::list<ObjectGuid>>(name));
    if (value && value->HasCachedValue())
        out = value->LazyGet();
}

// A hostile the bot sees: in the world, alive, not friendly, and seen (stealth and invisibility detection, as the order targets check it).
Unit* SeenHostile(Player* bot, ObjectGuid guid)
{
    if (guid.IsEmpty() || guid == bot->GetGUID())
        return nullptr;
    Unit* unit = ObjectAccessor::GetUnit(*bot, guid);
    if (!unit || !unit->IsInWorld() || !unit->IsAlive())
        return nullptr;
    if (BotMgr::Instance().IsBot(unit->GetGUID()) || bot->IsFriendlyTo(unit))
        return nullptr;
    if (!CanSeeOrDetectCompat(bot, unit))
        return nullptr;
    return unit;
}

void AddHostile(CV::Snapshot& snapshot, CV::HostileSet& taken, Player* bot, ObjectGuid guid)
{
    if (taken.Full() || guid.IsEmpty() || taken.Contains(RawOf(guid)))
        return;
    Unit* unit = SeenHostile(bot, guid);
    if (!unit || !taken.Add(RawOf(guid)))
        return;
    CV::Hostile* hostile = snapshot.AddHostile();
    if (!hostile)
        return;
    hostile->guid = RawOf(guid);
    hostile->entry = unit->GetEntry();
    hostile->x = unit->GetPositionX();
    hostile->y = unit->GetPositionY();
    hostile->z = unit->GetPositionZ();
    hostile->hpPct = uint32(unit->GetHealthPct());
    hostile->target = RawOf(unit->GetTarget());
    hostile->casting = CurrentSpellId(unit);
    hostile->stealthed = unit->HasStealthAura();
    Creature* creature = unit->ToCreature();
    hostile->evading = creature && creature->IsInEvadeMode();
    hostile->crowdControlled = unit->HasUnitState(UNIT_STATE_STUNNED | UNIT_STATE_CONFUSED | UNIT_STATE_FLEEING | UNIT_STATE_ROOT);
    hostile->reaction = bot->IsHostileTo(unit) ? 'h' : bot->IsFriendlyTo(unit) ? 'f' : 'n';
    hostile->critter = unit->IsCritter();
    hostile->civilian = creature && creature->IsCivilian();
    hostile->guard = creature && creature->IsGuard();
    hostile->unattackable = unit->HasUnitFlag(UNIT_FLAG_UNINTERACTIBLE) ||
        unit->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE_2 | UNIT_FLAG_IMMUNE_TO_PC);

    // Engaged: the top of its own threat list, in % of the top entry.
    if (!unit->IsInCombat() || !unit->CanHaveThreatList())
        return;
    CV::ThreatTop* top = nullptr;
    for (ThreatReference const* ref : unit->GetThreatManager().GetUnsortedThreatList())
    {
        if (!ref || !ref->GetVictim())
            continue;
        if (!top)
        {
            top = snapshot.AddThreat(hostile->guid);
            if (!top)
                return;
        }
        top->Push(RawOf(ref->GetVictim()->GetGUID()), ref->GetThreat());
    }
    if (top && !top->count)
        snapshot.DropLastThreat();
}

void Collect(Player* lead, std::vector<Player*> const& bots, CV::Snapshot& snapshot)
{
    static std::list<ObjectGuid> cached;
    snapshot.Clear();
    snapshot.lead = RawOf(lead->GetGUID());

    for (Player* bot : bots)
    {
        CV::PartyMember& member = snapshot.AddPartyMember();
        member.guid = RawOf(bot->GetGUID());
        member.name = bot->GetName();
        member.hp = uint32(bot->GetHealth());
        member.maxHp = uint32(bot->GetMaxHealth());
        Powers const powerType = bot->GetPowerType();
        member.powerType = uint8(powerType);
        member.power = bot->GetPower(powerType);
        member.maxPower = bot->GetMaxPower(powerType);
        member.x = bot->GetPositionX();
        member.y = bot->GetPositionY();
        member.z = bot->GetPositionZ();
        member.o = bot->GetOrientation();
        member.map = bot->GetMapId();
        member.instance = bot->GetInstanceId();
        ObjectGuid target = bot->GetTarget();
        if (target.IsEmpty())
            if (Unit* victim = bot->GetVictim())
                target = victim->GetGUID();
        member.target = RawOf(target);
        member.casting = CurrentSpellId(bot);
        member.dead = !bot->IsAlive();
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot->GetGUID());
        member.state = StateLetter(ai, bot);
        if (ai)
            if (ai::Engine* engine = ai->GetCurrentEngine())
            {
                member.action = engine->GetLastOutcomeName();
                member.result = engine->GetLastOutcomeResult();
                if (char const* reason = FailReason(engine->GetLastOutcomeCastFail()))
                    member.reason = reason;
            }
    }

    CV::HostileSet taken;
    for (Player* bot : bots)
    {
        if (taken.Full() || !bot->IsInWorld() || !bot->IsAlive())
            continue;
        // What it fights first, then what it merely sees.
        if (Unit* victim = bot->GetVictim())
            AddHostile(snapshot, taken, bot, victim->GetGUID());
        AddHostile(snapshot, taken, bot, bot->GetTarget());
        for (Unit* attacker : bot->getAttackers())
            if (attacker)
                AddHostile(snapshot, taken, bot, attacker->GetGUID());
        ReadCachedGuidList(PlayerbotAIStorage::Instance().GetAI(bot->GetGUID()), "attackers", cached);
        for (ObjectGuid const& guid : cached)
            AddHostile(snapshot, taken, bot, guid);
    }
    // Then everything the bots' own sight lists hold, up to the cap.
    for (Player* bot : bots)
    {
        if (taken.Full() || !bot->IsInWorld() || !bot->IsAlive())
            continue;
        ReadCachedGuidList(PlayerbotAIStorage::Instance().GetAI(bot->GetGUID()), "possible targets", cached);
        for (ObjectGuid const& guid : cached)
            AddHostile(snapshot, taken, bot, guid);
    }
}
} // namespace ViewFeed

void UpdateView(uint32 diff)
{
    std::map<ObjectGuid, ViewFeed::Feed>& feeds = ViewFeed::Feeds();
    std::vector<ObjectGuid> const on = ViewCommanders();
    if (on.empty())
    {
        feeds.clear();
        return;
    }
    std::unordered_set<uint64> standing;
    for (ObjectGuid commander : on)
        standing.insert(commander.GetCounter());
    for (auto it = feeds.begin(); it != feeds.end();)
    {
        if (standing.count(it->first.GetCounter()))
            ++it;
        else
            it = feeds.erase(it);
    }

    uint32 const interval = sPlayerbotAIConfig.remoteCommanderViewMs;
    for (ObjectGuid commanderGuid : on)
    {
        ViewFeed::Feed& feed = feeds[commanderGuid];
        Player* commander = ObjectAccessor::FindPlayer(commanderGuid);
        bool const reachable = commander && commander->IsInWorld() && commander->GetSession();
        bool const due = feed.pacer.Due(diff, interval);
        if (!reachable)
        {
            feed.pacer.Abandon();
            continue;
        }
        if (due)
        {
            ObjectGuid leadGuid;
            std::vector<ObjectGuid> members;
            Player* lead = nullptr;
            std::vector<Player*> bots;
            if (cmd::ResolveBinding(commanderGuid, leadGuid, members))
            {
                lead = ObjectAccessor::FindPlayer(leadGuid);
                if (lead && lead->IsInWorld())
                    bots.push_back(lead);
                for (ObjectGuid guid : members)
                    if (guid != leadGuid)
                        if (Player* bot = ObjectAccessor::FindPlayer(guid); bot && bot->IsInWorld())
                            bots.push_back(bot);
            }
            if (lead && !bots.empty())
            {
                ViewFeed::Collect(lead, bots, ViewFeed::Snapshot());
                feed.pacer.Start(CV::BuildFrame(ViewFeed::Snapshot(), ++feed.seq, feed.frame, feed.scratch));
            }
            else
                feed.pacer.Abandon();
        }
        if (!feed.pacer.Pending())
            continue;
        size_t first = 0;
        size_t const count = feed.pacer.NextBatch(first);
        for (size_t i = 0; i < count; ++i)
            addon::Send(commander, feed.frame.lines[first + i]);
    }
}
}
}

#else

namespace TortoiseBots
{
namespace cmd
{
void LoadFeeds() {}
void UpdateFeeds(uint32) {}
void UpdateView(uint32) {}
void FillFeeds(std::vector<::TortoiseBots::CommanderTelemetry::BindingInfo>&) {}
void FillRaidBotDetail(Player*, ::TortoiseBots::CommanderTelemetry::BotExtra&, uint32) {}
bool FeedsActive() { return false; }
bool ResolveWireUnit(ObjectGuid, uint64_t, ObjectGuid&) { return false; }
}
}

#endif
