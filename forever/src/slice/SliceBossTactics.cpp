#include "playerbot/TankPostLifetime.h"
#include "playerbot/playerbot.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/BossStandMgr.h"
#include "playerbot/BossStandReaderPolicy.h"
#include "playerbot/BossTacticsFiveManPolicy.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "playerbot/strategy/actions/MovementActions.h"
#include "playerbot/strategy/values/LastMovementValue.h"
#include "playerbot/policy/move/BotSwimPolicy.h"
#include <cstdio>
#include "SpellAuraDefines.h"
#include "playerbot/RaidStrategyPolicy.h"
#include "playerbot/strategy/generic/BossTacticsStrategy.h"
#include "playerbot/strategy/actions/GenericSpellActions.h"
#include "playerbot/strategy/generic/DungeonStrategy.h"
#include "playerbot/strategy/generic/RaidDungeonStrategies.h"
#include "playerbot/strategy/actions/RaidStrategyActions.h"
#include "playerbot/strategy/triggers/BossTacticsTriggers.h"
#include "playerbot/strategy/triggers/DungeonTriggers.h"
#include "playerbot/strategy/triggers/RaidStrategyTriggers.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/values/PartyMemberToHeal.h"
#include "playerbot/strategy/values/HealerCoverage.h"
#include "playerbot/strategy/values/ThreatValues.h"
#include "playerbot/policy/raid/UseObjectPolicy.h"
#include "playerbot/policy/raid/RangedOnlyPolicy.h"
#include "playerbot/policy/raid/BurnManaPolicy.h"
#include "playerbot/policy/raid/TankSwapPolicy.h"
#include "host/TbGameObjectUse.h"
#include "host/TbGuidKey.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/ProtectionPotionPolicy.h"
#include "playerbot/HealReservePolicy.h"
#include "playerbot/BossMovementOwnerPolicy.h"
#include "playerbot/AvoidAoePolicy.h"
#include "playerbot/strategy/values/NearestGameObjects.h"
#include "runtime/CommandedGroupQuery.h"
#include "runtime/PlayerbotAIStorage.h"
#include "Pet.h"
#include "host/TbUnitHelpers.h"
#include "Creature.h"
#include "GameObject.h"
#include "Group.h"
#include "Map.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "PathGenerator.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "SpellAuras.h"
#include "SpellMgr.h"
#include "Timer.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "CellImpl.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>
#include <atomic>
#include <unordered_map>

namespace ai
{
namespace
{
bool Wanted(Player* bot)
{
    return bot && bot->IsInWorld() && !bot->IsBeingTeleported() && BossTacticsMap(bot->GetMapId()) &&
        BossTacticsWanted(sPlayerbotAIConfig.dungeonTactics,TortoiseBots::BotCommands::IsInCommandedGroup(bot),
            GetBossTactics().HasMap(bot->GetMapId()) || GetBossStands().HasMap(bot->GetMapId()));
}
bool Ready(PlayerbotAI* ai,Player* bot)
{
    return ai && Wanted(bot) && bot->IsAlive() && ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT);
}
bool Engaged(Player* bot,Unit* unit)
{
    if (!unit || !unit->IsAlive() || unit->GetMap()!=bot->GetMap() || !unit->IsInCombat() ||
        !bot->IsValidAttackTarget(unit) || bot->GetDistance(unit)>80) return false;
    Creature* creature=unit->ToCreature();
    if (!creature || creature->IsInEvadeMode()) return false;
    if (unit->IsInCombatWith(bot)) return true;
    Unit* victim=unit->GetVictim();
    Player* player=victim?victim->GetCharmerOrOwnerPlayerOrPlayerItself():nullptr;
    return player && bot->GetGroup() && player->GetGroup()==bot->GetGroup();
}
// The per-encounter fight switch reads the core's dungeon-boss flag, not the rule rows: a raid's own rows and movements
// arrive with its raid ticket, and the encounter still starts and ends its fight strategy while it has none. The opt-in
// gate is the boss tactics' own; its row term is the raid map itself, which the map above already is.
bool RaidFightWanted(Player* bot)
{
    return bot && bot->IsInWorld() && !bot->IsBeingTeleported() && RaidTacticsMap(bot->GetMapId()) &&
        BossTacticsWanted(sPlayerbotAIConfig.dungeonTactics,TortoiseBots::BotCommands::IsInCommandedGroup(bot),true);
}
// A boss encounter for the fight switch: the core's dungeon-boss flag, or a boss the data leaves unflagged until its
// rule rows name it (the Four Horsemen carry no dungeon-boss flag in this world data).
bool RaidBossUnit(Unit* unit,std::uint32_t map)
{
    Creature* creature=unit?unit->ToCreature():nullptr;
    if (!creature) return false;
    return creature->IsDungeonBoss() || GetBossTactics().Rows(map,creature->GetEntry())!=nullptr;
}
Unit* EngagedRaidBoss(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !RaidFightWanted(bot)) return nullptr;
    std::set<ObjectGuid> seen;
    for (char const* key:{"attackers","possible targets no los"})
        for (ObjectGuid guid:ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>(key)->Get())
        {
            Unit* unit=ai->GetUnit(guid);
            if (!unit || !seen.insert(guid).second || !Engaged(bot,unit)) continue;
            if (RaidBossUnit(unit,bot->GetMapId())) return unit;
        }
    return nullptr;
}
uint32 CastId(Unit* unit,CurrentSpellTypes slot)
{
    Spell* spell=unit->GetCurrentSpell(slot);
    return spell?spell->GetSpellInfo()->Id:0;
}
struct ScanCache
{
    unsigned depth=0;
    PlayerbotAI* ai=nullptr;
    Player* bot=nullptr;
    uint32 tick=0;
    BossTacticTable const* table=nullptr;
    BossTacticsFight fight;
};
thread_local ScanCache cache;
void Note(Player* bot,char const* rule,Unit* target)
{
    sLog.outString("FiveMan tactic bot=%s map=%u rule=%s target=%u",bot->GetName().c_str(),bot->GetMapId(),rule,target?target->GetEntry():0);
}
bool Ordered(PlayerbotAI* ai)
{
    return !ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get().IsEmpty();
}
class CheckedMove : public MovementAction
{
public:
    explicit CheckedMove(PlayerbotAI* ai):MovementAction(ai,"five-man checked move") { }
    // The refusals that say "not now" (a cast, a spline still running, a hold), not "no path there".
    bool Busy() const
    {
        if (!ai->CanMove() || bot->IsNonMeleeSpellCast(false) || !bot->movespline->Finalized()) return true;
        if (ai->HasStrategy("stay",BotState::BOT_STATE_COMBAT) && !ai->HasPullWindow()) return true;
        return ai->HasStrategy("passive",BotState::BOT_STATE_COMBAT);
    }
    bool Run(float x,float y,float z,Unit* facing=nullptr)
    {
        if (Busy()) return false;
        float height=bot->GetMap()->GetHeight(bot->GetPhaseShift(),x,y,z+3);
        if (!std::isfinite(height) || std::abs(height-z)>4 || !IsMovingAllowed(bot->GetMapId(),x,y,height)) return false;
        PathGenerator path(bot);
        if (!path.CalculatePath(x,y,height) || path.GetPathType()!=PATHFIND_NORMAL) return false;
        auto const& points=path.GetPath();
        if (points.size()<2 || std::hypot(points.back().x-x,points.back().y-y)>1.5f) return false;
        float total=0;
        for (size_t i=1;i<points.size();++i)
        {
            auto const& a=points[i-1];auto const& b=points[i];
            float length=(b-a).length();
            if (!std::isfinite(length) || (total+=length)>60) return false;
            unsigned count=unsigned(std::ceil(length/0.5f))+1;
            for (unsigned j=0;j<=count;++j)
            {
                auto p=a+(b-a)*(float(j)/count);
                if (!IsMovingAllowed(bot->GetMapId(),p.x,p.y,p.z) ||
                    IsHazardNearPosition(WorldPosition(bot->GetMapId(),p.x,p.y,p.z))) return false;
            }
        }
        Movement::MoveSplineInit move(bot);
        move.MovebyPath(points);move.SetWalk(false);
        if (facing) { bot->SetFacingToObject(facing);move.SetOrientationFixed(true); }
        move.Launch();return true;
    }
};
// What a bot remembers between reads of a stand set: the window hold (BossStandPolicy.h StandHold) and the seats the
// mover refused (StandFailure). Bots tick on several map threads, so the map is locked; readers skip the lock while
// no bot keeps anything (the usual case outside a stand window).
struct StandReaderState
{
    std::mutex lock;
    std::unordered_map<std::uint64_t,StandHold> holds;
    std::unordered_map<std::uint64_t,StandFailure> failures;
    std::unordered_map<std::uint64_t,StandSkipLog> skips;
};
StandReaderState& StandReader()
{
    static StandReaderState state;
    return state;
}
std::atomic<std::uint32_t> standReaderSize{0};
struct StandMemory
{
    StandHold hold;
    StandFailure failure;
    StandSkipLog skip;
};
bool ReadStandMemory(std::uint64_t key,StandMemory& out)
{
    if (!standReaderSize.load(std::memory_order_relaxed)) return false;
    std::lock_guard<std::mutex> lock(StandReader().lock);
    auto hold=StandReader().holds.find(key);
    auto failure=StandReader().failures.find(key);
    auto skip=StandReader().skips.find(key);
    if (hold==StandReader().holds.end() && failure==StandReader().failures.end() && skip==StandReader().skips.end()) return false;
    if (hold!=StandReader().holds.end()) out.hold=hold->second;
    if (failure!=StandReader().failures.end()) out.failure=failure->second;
    if (skip!=StandReader().skips.end()) out.skip=skip->second;
    return true;
}
void WriteStandMemory(std::uint64_t key,StandHold const* hold,StandFailure const* failure,StandSkipLog const* skip=nullptr)
{
    std::lock_guard<std::mutex> lock(StandReader().lock);
    if (hold) StandReader().holds[key]=*hold; else StandReader().holds.erase(key);
    if (failure) StandReader().failures[key]=*failure; else StandReader().failures.erase(key);
    if (skip) StandReader().skips[key]=*skip; else StandReader().skips.erase(key);
    standReaderSize.store(static_cast<std::uint32_t>(StandReader().holds.size()+StandReader().failures.size()+StandReader().skips.size()),
        std::memory_order_relaxed);
}
void ForgetStandMemory(std::uint64_t key)
{
    if (!standReaderSize.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> lock(StandReader().lock);
    StandReader().holds.erase(key);
    StandReader().failures.erase(key);
    StandReader().skips.erase(key);
    standReaderSize.store(static_cast<std::uint32_t>(StandReader().holds.size()+StandReader().failures.size()+StandReader().skips.size()),
        std::memory_order_relaxed);
}
StandRole StandRoleFor(PlayerbotAI* ai,Player* bot)
{
    if (PlayerbotAI::IsTank(bot)) return StandRole::Tank;
    return StandRoleOf(false,PlayerbotAI::IsHeal(bot),ai->IsRanged(bot));
}
}
namespace
{
// Whether a kind's own opt-in key is off. Every gated kind keeps its own key so a server that never turned one on
// behaves exactly as before that kind existed.
bool RowKindKeyOff(BossTacticKind kind)
{
    switch(kind)
    {
        case BossTacticKind::DpsHoldAfter: case BossTacticKind::DispelPriority: case BossTacticKind::FleeOnAura:
        case BossTacticKind::FreezeOnAura: case BossTacticKind::TauntAfterCast: case BossTacticKind::SwapOnAura:
            return !sPlayerbotAIConfig.dungeonRunAuraTactics;
        case BossTacticKind::UseObject: return !sPlayerbotAIConfig.dungeonRunUseObject;
        case BossTacticKind::BurnMana: return !sPlayerbotAIConfig.dungeonRunBurnMana;
        case BossTacticKind::RangedOnly: return !sPlayerbotAIConfig.dungeonRunRangedOnly;
        case BossTacticKind::GateHold: return !sPlayerbotAIConfig.dungeonRunGateHold;
        case BossTacticKind::TankPost: return !sPlayerbotAIConfig.dungeonRunTankPost;
        default: return false;
    }
}
}
// The memos of the owner rule (TickMemo) key on this epoch and are read only inside an open scope: a new scope is a
// new epoch, so nothing they hold (a post task's Unit*) is reused after the update that read it.
static thread_local uint32 scanScopeEpoch=0;
BossTacticsScanScope::BossTacticsScanScope() { if (!cache.depth++) { ++scanScopeEpoch;cache.ai=nullptr;cache.bot=nullptr;cache.fight={}; } }
static bool ScanScopeOpen() { return cache.depth>0; }
BossTacticsScanScope::~BossTacticsScanScope() { if (cache.depth && !--cache.depth) { cache.ai=nullptr;cache.bot=nullptr;cache.fight={}; } }
// The one explicitly supported passive add: Viscidus' glob while its encounter is in progress. The glob's empty
// AttackStart never starts combat, but the instance data still names the live encounter when the invisible boss is
// missing from the target lists.
constexpr uint32 kAq40MapId = 531;
constexpr uint32 kViscidusEntry = 15299;
constexpr uint32 kViscidusGlobEntry = 15667;
constexpr uint32 kViscidusEncounterType = 7;   // pinned classic_temple_of_ahnqiraj.h:48 TYPE_VISCIDUS=7; TYPE_OURO=8 (not the Wrath enum)

bool PassiveKillFirstAdd(uint32 map,uint32 bossEntry,uint32 targetEntry)
{
    return map==kAq40MapId && bossEntry==kViscidusEntry && targetEntry==kViscidusGlobEntry;
}

bool ViscidusEncounterActive(Player* bot)
{
    InstanceScript* script=bot?bot->GetInstanceScript():nullptr;
    return script && script->GetData(kViscidusEncounterType)==IN_PROGRESS;
}

bool PassiveKillFirstTarget(PlayerbotAI* ai,Player* bot,Unit* unit)
{
    if (!ai || !bot || !unit || !bot->IsInCombat() || !unit->IsAlive() || unit->GetMap()!=bot->GetMap() ||
        !bot->IsValidAttackTarget(unit) || !ViscidusEncounterActive(bot)) return false;
    for (BossTacticRow const& row:GetBossTactics().RowsOnMap(bot->GetMapId()))
        if (row.kind==BossTacticKind::KillFirst && PassiveKillFirstAdd(row.map,row.bossEntry,row.targetEntry) &&
            row.targetEntry==unit->GetEntry()) return true;
    return false;
}

BossTacticsFight ScanBossTactics(PlayerbotAI* ai,Player* bot)
{
    BossTacticsFight fight;
    if (!Ready(ai,bot)) return fight;
    auto const& table=GetBossTactics();
    uint32 const tick=ai->UpdateTick();
    if (cache.depth && cache.ai==ai && cache.bot==bot && cache.tick==tick && cache.table==&table) return cache.fight;
    std::set<ObjectGuid> seen;
    std::vector<uint32> entries;
    std::vector<std::vector<Unit*>> entryUnits;
    for (char const* key:{"attackers","possible targets no los"})
        for (ObjectGuid guid:ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>(key)->Get())
        {
            Unit* unit=ai->GetUnit(guid);
            if (!unit || seen.count(guid) || !Engaged(bot,unit)) continue;
            seen.insert(guid);
            fight.units.push_back(unit);
            auto it=std::find(entries.begin(),entries.end(),unit->GetEntry());
            if (it==entries.end()) { entries.push_back(unit->GetEntry());entryUnits.push_back({unit}); }
            else entryUnits[it-entries.begin()].push_back(unit);
        }
    // Viscidus' globs are passive and the invisible boss may be missing from both target lists. Only the explicit
    // Viscidus glob row gets this fallback, and only while its instance encounter is in progress. It applies whether
    // the glob is untouched or already in combat: either way the boss row supplies the encounter context.
    if (bot->IsInCombat() && ViscidusEncounterActive(bot))
    {
        auto const rowsOnMap=table.RowsOnMap(bot->GetMapId());
        std::set<ObjectGuid> passiveSeen;
        for (char const* key:{"attackers","possible targets no los"})
            for (ObjectGuid guid:ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>(key)->Get())
            {
                if (!passiveSeen.insert(guid).second) continue;
                Unit* unit=ai->GetUnit(guid);
                if (!unit || unit->GetMap()!=bot->GetMap()) continue;
                uint32 bossEntry=0;
                for (BossTacticRow const& row:rowsOnMap)
                    if (row.kind==BossTacticKind::KillFirst && PassiveKillFirstAdd(row.map,row.bossEntry,row.targetEntry) &&
                        row.targetEntry==unit->GetEntry())
                    { bossEntry=row.bossEntry;break; }
                if (!PassiveKillFirstCandidate(bot->IsInCombat(),bot->IsValidAttackTarget(unit),unit->IsAlive(),
                        bossEntry!=0) || !PassiveKillFirstTarget(ai,bot,unit)) continue;
                if (std::find(fight.units.begin(),fight.units.end(),unit)==fight.units.end())
                    fight.units.push_back(unit);
                if (std::find(entries.begin(),entries.end(),bossEntry)==entries.end())
                { entries.push_back(bossEntry);entryUnits.push_back({}); }
            }
    }
    uint32 const map=bot->GetMapId();
    for (size_t i=0;i<entries.size();++i)
    {
        auto* rows=table.Rows(map,entries[i]);
        if (!rows) continue;
        // The health band reads the row's boss entry, never an add's: the same-entry unit with the highest max health
        // (the real boss over a clone), then the highest current %.
        std::vector<BossGateUnit> gateUnits;
        for (Unit* unit:entryUnits[i])
        {
            BossGateUnit gate;
            gate.maxHealth=unit->GetMaxHealth();
            gate.hpPct=int(unit->GetHealthPct());
            gate.guid=TortoiseBots::guid::Key(unit->GetGUID());
            gateUnits.push_back(gate);
        }
        int const gatePick=PickBossGateUnit(gateUnits);
        int const bossHpPct=gatePick<0?0:gateUnits[gatePick].hpPct;
        for (auto const& row:*rows)
        {
            if (!TacticKindRuns(map,row.kind) || RowKindKeyOff(row.kind)) continue;
            // tank_post's health band is the kind's own arming gate, read under its own key.
            bool const tankPost=row.kind==BossTacticKind::TankPost;
            if (!RowGateOpen(row,tankPost?true:sPlayerbotAIConfig.dungeonRunAuraTactics,bossHpPct,
                    row.botAura && bot->HasAura(row.botAura))) continue;
            fight.rows.push_back(&row);
        }
    }
    if (cache.depth) { cache.ai=ai;cache.bot=bot;cache.tick=tick;cache.table=&table;cache.fight=fight; }
    return fight;
}
BossInterruptScan FindBossInterrupt(PlayerbotAI* ai,Player*,BossTacticsFight const& fight)
{
    for (Unit* unit:fight.units)
        if (IsInterruptListed(fight.rows,unit->GetEntry(),CastId(unit,CURRENT_GENERIC_SPELL)) ||
            IsInterruptListed(fight.rows,unit->GetEntry(),CastId(unit,CURRENT_CHANNELED_SPELL)))
            for (char const* spell:{"shield bash","pummel","kick","counterspell","earth shock","silence","spell lock"})
                if (ai->IsInterruptableSpellCasting(unit,std::string(spell),true) && ai->CanCastSpell(std::string(spell),unit)) return {unit,spell};
    return {};
}
Unit* FindBossKillFirst(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    if (PlayerbotAI::IsTank(bot) || PlayerbotAI::IsHeal(bot) || Ordered(ai)) return nullptr;
    FiveManKillFirstPick pick;
    for (size_t i=0;i<fight.units.size();++i)
    {
        Unit* unit=fight.units[i];
        if (unit->HasBreakableByDamageCrowdControlAura()) continue;
        int priority=256;
        for (auto* row:fight.rows)
            if (row->kind==BossTacticKind::KillFirst && TacticSubjectEntry(*row)==unit->GetEntry() &&
                int(row->priority)<priority)
                priority=int(row->priority);
        if (priority>=256) continue;
        Unit* victim=unit->GetVictim();
        Player* victimPlayer=victim?victim->GetCharmerOrOwnerPlayerOrPlayerItself():nullptr;
        bool const victimIsHealer=victimPlayer && bot->GetGroup() && victimPlayer->GetGroup()==bot->GetGroup() &&
            PlayerbotAI::IsHeal(victimPlayer);
        ConsiderFiveManKillFirst(pick,int(i),{priority,bot->GetDistance(unit),victimIsHealer});
    }
    return pick.index>=0?fight.units[size_t(pick.index)]:nullptr;
}
Unit* FindBossFrontDanger(PlayerbotAI*,Player* bot,BossTacticsFight const& fight)
{
    if (PlayerbotAI::IsTank(bot)) return nullptr;
    for (auto* row:fight.rows)
        if (row->kind==BossTacticKind::Behind)
            for (Unit* unit:fight.units)
                if (unit->GetEntry()==TacticSubjectEntry(*row) && unit->GetVictim() && unit->GetVictim()!=bot &&
                    InsideBossFront(unit->GetPositionX(),unit->GetPositionY(),unit->GetOrientation(),bot->GetPositionX(),bot->GetPositionY(),row->param)) return unit;
    return nullptr;
}
float CastDangerOf(BossTacticsFight const& fight,Unit* unit)
{
    return unit?ListedCastRadius(fight.rows,unit->GetEntry(),CastId(unit,CURRENT_GENERIC_SPELL),CastId(unit,CURRENT_CHANNELED_SPELL)):0;
}
bool HoldsCasterCast(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight,Unit* caster)
{
    if (!PlayerbotAI::IsTank(bot)) return false;
    Unit* victim=caster->GetVictim();
    Player* victimPlayer=victim?victim->ToPlayer():nullptr;
    bool const onBot=victim==bot;
    bool const onNonTank=victimPlayer && !PlayerbotAI::IsTank(victimPlayer);
    bool const tankHoldRow=HasTankHold(fight.rows,caster->GetEntry());
    // A hold can leave "current target" behind, so a tank whose "tank target" is the caster counts too; the value is read
    // only for a caster a tank_hold row lists.
    bool const targetsCaster=ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get()==caster ||
        (tankHoldRow && ai->GetAiObjectContext()->GetValue<Unit*>("tank target")->Get()==caster);
    bool const allRow=sPlayerbotAIConfig.dungeonRunAvoidCastAll &&
        AvoidCastAllRow(fight.rows,caster->GetEntry(),CastId(caster,CURRENT_GENERIC_SPELL),
            CastId(caster,CURRENT_CHANNELED_SPELL));
    return HoldsCaster(true,onBot,onNonTank,targetsCaster,tankHoldRow,allRow);
}
BossCastDanger FindBossCastDanger(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    for (Unit* unit:fight.units)
    {
        float radius=CastDangerOf(fight,unit);
        if (radius<=0 || HoldsCasterCast(ai,bot,fight,unit)) continue;
        if (bot->GetExactDist(unit)<radius+2) return {unit,radius};
    }
    return {};
}
// The one movement owner of this bot this tick (BossMovementOwnerPolicy.h); defined after the movers' finders.
BossMover BossMovementOwnerOf(PlayerbotAI* ai,Player* bot);
bool MoverYields(PlayerbotAI* ai,Player* bot,BossMover self)
{
    return BossMoverYields(BossMovementOwnerOf(ai,bot),self);
}

bool StandBossEntryAliveNearby(Player* bot,std::uint32_t entry)
{
    if (!bot || !entry) return false;
    std::list<Creature*> found;
    Trinity::AllCreaturesOfEntryInRange check(bot,entry,100.0f);
    Trinity::CreatureListSearcher<Trinity::AllCreaturesOfEntryInRange> searcher(bot,found,check);
    Cell::VisitGridObjects(bot,searcher,100.0f);
    for (Creature* creature:found)
        if (creature && creature->IsAlive() && creature->GetMap()==bot->GetMap()) return true;
    return false;
}

BossStandTarget FindBossStand(PlayerbotAI* ai,Player* bot)
{
    if (!Ready(ai,bot)) { ForgetStandMemory(GuidKeyCompat(bot->GetGUID()));return {}; }
    std::uint64_t const self=GuidKeyCompat(bot->GetGUID());
    StandRole const role=StandRoleFor(ai,bot);
    std::uint32_t const mapId=bot->GetMapId();
    std::uint32_t const now=WorldTimer::getMSTime();
    StandMemory memory;
    ReadStandMemory(self,memory);

    // One pass over the engaged units: the first boss whose stand set is open (or still held) is the one this read
    // seats the bot for. While a hold is armed only its own boss is read, so another boss with rows cannot clear it;
    // a hold whose boss has died or changed entry (Sneed's Shredder 642 -> Sneed 643) is dropped first.
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    bool heldBossInFight=false;
    if (memory.hold.armed)
        for (Unit* unit:fight.units)
            if (unit && unit->IsAlive() && unit->GetEntry()==memory.hold.bossEntry) { heldBossInFight=true;break; }
    bool const heldBossAlive=heldBossInFight || (memory.hold.armed && StandBossEntryAliveNearby(bot,memory.hold.bossEntry));
    if (StandHoldBossGone(memory.hold,heldBossInFight,heldBossAlive))
    {
        memory.hold=StandHold();
        WriteStandMemory(self,&memory.hold,&memory.failure,&memory.skip);
    }
    bool sawBoss=false;
    Unit* boss=nullptr;
    std::vector<BossStandRow> const* rows=nullptr;
    std::uint32_t casting=0;
    bool stoppedNoTarget=false;
    std::vector<const BossStandRow*> points;
    for (Unit* unit:fight.units)
    {
        if (!unit) continue;
        // A tank row only seats the tank that already holds the boss at melee range (the RFC row's rule).
        if (role==StandRole::Tank && (unit->GetVictim()!=bot || !bot->IsWithinMeleeRange(unit))) continue;
        auto* unitRows=GetBossStands().Rows(mapId,unit->GetEntry());
        if (!unitRows) continue;
        if (memory.hold.armed && memory.hold.bossEntry && unit->GetEntry()!=memory.hold.bossEntry) continue;
        sawBoss=true;
        casting=CastId(unit,CURRENT_GENERIC_SPELL);
        stoppedNoTarget=unit->IsStopped() && unit->GetTarget().IsEmpty();
        points=StandPointsNow(*unitRows,role,unit->GetPositionX(),unit->GetPositionY(),casting,
            [unit](std::uint32_t aura){return unit->HasAura(aura);},memory.hold,now,stoppedNoTarget);
        if (!points.empty()) { boss=unit;rows=unitRows;break; }
    }
    if (!boss)
    {
        // A boss that dropped off the attacker list for a tick keeps the seat until the hold runs out (StandPointsNow
        // cleared the hold itself when it saw a boss and the hold was over).
        bool const keep=memory.hold.armed && (sawBoss || std::uint32_t(now-memory.hold.lastOpenMs)<memory.hold.holdMs);
        if (keep) WriteStandMemory(self,&memory.hold,&memory.failure);
        else ForgetStandMemory(self);
        return {};
    }

    // The bots that share the seats: this group's bots of the same role that take part by one rule for every bot that
    // evaluates the plan (StandMemberCounts), so all of them compute the same one. A bot elsewhere in the instance, or
    // one the boss is not fighting, reserves no seat.
    auto const candidateOf=[&](Player* member,StandHold const& memberHold){
        StandCandidate candidate;
        candidate.id=GuidKeyCompat(member->GetGUID());
        candidate.x=member->GetPositionX();
        candidate.y=member->GetPositionY();
        candidate.engaged=StandMemberEngaged(boss->GetThreatManager().GetThreat(member)>0.0f,boss->GetVictim()==member,
            sPlayerbotAIConfig.bossStandWholeRaid,member->IsInCombat(),boss->IsInCombat());
        candidate.holdsSameAnchor=memberHold.armed && memberHold.bossEntry==boss->GetEntry() &&
            memberHold.anchor==points[0]->anchor;
        return candidate;
    };
    std::vector<StandCandidate> members;
    members.push_back(candidateOf(bot,memory.hold));
    if (Group* group=bot->GetGroup())
        for (Player* member:LiveGroupMembers(group))
        {
            if (!member || member==bot || !member->IsInWorld() || !member->IsAlive() || member->GetMapId()!=mapId) continue;
            PlayerbotAI* memberAi=PlayerbotAIStorage::Instance().GetAI(member);
            if (!memberAi || !memberAi->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) continue;
            if (StandRoleFor(memberAi,member)!=role) continue;
            StandMemory memberMemory;
            ReadStandMemory(GuidKeyCompat(member->GetGUID()),memberMemory);
            members.push_back(candidateOf(member,memberMemory.hold));
        }

    StandReadSeat seat=ReadStandSeat(*rows,role,boss->GetPositionX(),boss->GetPositionY(),casting,
        [boss](std::uint32_t aura){return boss->HasAura(aura);},stoppedNoTarget,memory.hold,now,members,self);
    // A seat the mover refused three times in a row is given up on (the reach and the dodge take over) until the
    // window re-seats the bot.
    if (seat.valid && StandSeatGivenUp(memory.failure,seat.x,seat.y)) seat.valid=false;
    // A seat is used only while it fits the fight as it is now (#1288): the boss's current position, range, line of
    // sight, and for a healer its tank's heal range; otherwise the bot fights from where it stands.
    if (seat.valid)
    {
        bool const los=IsInLineOfSightCompat(bot->GetMap(),seat.x,seat.y,seat.z+bot->GetCollisionHeight()*0.5f,
            boss->GetPositionX(),boss->GetPositionY(),boss->GetPositionZ()+boss->GetCollisionHeight()*0.5f);
        Player* tank=role==StandRole::Healer?GetRaidTankRoles(ai).MainTank():nullptr;
        bool const hasTank=tank && tank!=bot && tank->IsAlive() && tank->GetMapId()==mapId;
        bool const inMelee=role==StandRole::Melee && bot->IsWithinMeleeRangeAt(Position(seat.x,seat.y,seat.z),boss);
        StandSeatSkip const skip=ValidateStandSeat(role,seat.x,seat.y,seat.z,
            boss->GetPositionX(),boss->GetPositionY(),boss->GetPositionZ(),los,hasTank,
            hasTank?tank->GetPositionX():0.0f,hasTank?tank->GetPositionY():0.0f,hasTank?tank->GetPositionZ():0.0f,
            HealReachLimit(ai),inMelee);
        if (skip!=StandSeatSkip::None)
        {
            seat.valid=false;
            if (StandSkipNote(memory.skip,seat.x,seat.y,skip))
                sLog.outString("FiveMan tactic bot=%s map=%u rule=stand-skip reason=%s seat=%.1f:%.1f",
                    bot->GetName().c_str(),mapId,StandSeatSkipName(skip),seat.x,seat.y);
        }
        else StandSkipNote(memory.skip,seat.x,seat.y,StandSeatSkip::None);
    }
    if (memory.hold.armed || memory.failure.count || memory.skip.reason!=StandSeatSkip::None)
        WriteStandMemory(self,&memory.hold,&memory.failure,&memory.skip);
    else ForgetStandMemory(self);
    if (!seat.valid) return {};
    return {true,false,seat.x,seat.y,seat.z};
}
namespace
{
uint32 NowMs() { return WorldTimer::getMSTime(); }

// One-second caches of the grid counts several picks ask about on the same tick. Each bot's map has its own entries:
// the bot guid, the operation, the entry and the radius identify a read.
enum class CountOp : uint32 { HoldBlockers = 0, FightingBlockers = 1, SolePick = 2 };
struct CountCacheValue { uint32 stamp = 0; uint64 value = 0; };
std::mutex g_countMutex;
std::map<std::tuple<uint64,uint32,uint32,uint32>,CountCacheValue> g_countCache;

uint64 CountEntry(Player* bot,uint32 entry,float range,CountOp op)
{
    std::list<Creature*> creatures;
    Trinity::AllCreaturesOfEntryInRange check(bot,entry,range);
    Trinity::CreatureListSearcher<Trinity::AllCreaturesOfEntryInRange> searcher(bot,creatures,check);
    Cell::VisitGridObjects(bot,searcher,range);
    if (op == CountOp::SolePick)
    {
        std::vector<SoleCandidate> candidates;
        for (Creature* c:creatures)
        {
            if (!c || !c->IsAlive()) continue;
            SoleCandidate cand;
            cand.guid=TortoiseBots::guid::Key(c->GetGUID());
            cand.hpPct=int(c->GetHealthPct());
            cand.inCombat=c->IsInCombat();
            cand.eligible=!c->IsInEvadeMode() && !c->HasBreakableByDamageCrowdControlAura();
            candidates.push_back(cand);
        }
        int const pick=PickSoleKill(candidates);
        return pick<0?0u:candidates[pick].guid;
    }
    uint32 count=0;
    for (Creature* c:creatures)
    {
        if (!c || !c->IsAlive()) continue;
        bool const notSelectable=!c->isTargetableForAttack();
        bool const counts=op==CountOp::HoldBlockers
            ? CountsAsBlocker(c->IsInCombat(),notSelectable)
            : CountsAsFightingBlocker(c->IsInCombat(),c->IsInEvadeMode(),notSelectable);
        if (counts) ++count;
    }
    return count;
}

uint64 CachedCount(Player* bot,CountOp op,uint32 entry,uint32 param)
{
    std::tuple<uint64,uint32,uint32,uint32> const key(TortoiseBots::guid::Key(bot->GetGUID()),uint32(op),entry,param);
    uint32 const now=NowMs();
    {
        std::lock_guard<std::mutex> lock(g_countMutex);
        auto const it=g_countCache.find(key);
        if (it!=g_countCache.end() && now-it->second.stamp<1000) return it->second.value;
    }
    uint64 const value=CountEntry(bot,entry,float(param),op);
    {
        std::lock_guard<std::mutex> lock(g_countMutex);
        auto& slot=g_countCache[key];
        slot.stamp=now;
        slot.value=value;
    }
    return value;
}

// dps_hold_after's fight-wide hold state, one per subject and row (BossTacticsPolicy.h DpsHoldState). Any bot's read
// feeds it, so a hold one bot sees applies to every bot that reads it.
std::mutex g_dpsHoldMutex;
std::map<DpsHoldKey,DpsHoldState> g_dpsHolds;
}

std::uint32_t HoldKillBlockers(PlayerbotAI* ai,std::uint32_t entry)
{
    Player* bot=ai?ai->GetBot():nullptr;
    if (!bot || !entry || !GetBossTactics().HasHoldMap(bot->GetMapId())) return 0;
    return std::uint32_t(CachedCount(bot,CountOp::HoldBlockers,entry,uint32(kHoldKillRangeYd)));
}

std::uint32_t GateHoldFighters(PlayerbotAI* ai,std::uint32_t entry,float radius)
{
    Player* bot=ai?ai->GetBot():nullptr;
    if (!bot || !entry || !GetBossTactics().HasGateHoldMap(bot->GetMapId())) return 0;
    return std::uint32_t(CachedCount(bot,CountOp::FightingBlockers,entry,uint32(std::max(1.0f,radius))));
}

std::uint64_t SoleKillGuid(PlayerbotAI* ai,std::uint32_t entry)
{
    Player* bot=ai?ai->GetBot():nullptr;
    if (!bot || !entry || !GetBossTactics().HasHoldMap(bot->GetMapId())) return 0;
    return CachedCount(bot,CountOp::SolePick,entry,uint32(kHoldKillRangeYd));
}

bool IsDpsHeld(PlayerbotAI* ai,Player* bot,Unit* unit,DpsHoldTrigger* trigger)
{
    if (trigger) *trigger=DpsHoldTrigger::None;
    if (!ai || !bot || !unit || !sPlayerbotAIConfig.dungeonRunAuraTactics) return false;
    if (!GetBossTactics().HasAuraTacticMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return false;
    if (PlayerbotAI::IsTank(bot) || PlayerbotAI::IsHeal(bot) ||
        !ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get().IsEmpty()) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    bool held=false;
    uint32 const now=NowMs();
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::DpsHoldAfter || TacticSubjectEntry(*row)!=unit->GetEntry()) continue;
        DpsHoldInputs in;
        in.engaged=true;
        in.gateOpen=RowGateOpen(*row,true,int(unit->GetHealthPct()),row->botAura && bot->HasAura(row->botAura));
        in.botEligible=row->botAura==0 || bot->HasAura(row->botAura);
        in.observer=TortoiseBots::guid::Key(bot->GetGUID());
        in.holdSec=row->param;
        in.untilTank=row->mode==TacticMode::UntilTank;
        in.blinkEnabled=row->mode==TacticMode::Blink;
        in.castEnabled=row->spellId!=0 && !in.blinkEnabled;
        in.castOrAuraSeen=row->spellId!=0 && (unit->HasAura(row->spellId) ||
            CastId(unit,CURRENT_GENERIC_SPELL)==row->spellId || CastId(unit,CURRENT_CHANNELED_SPELL)==row->spellId);
        in.gateEnabled=RowGateSet(*row);
        in.engageEnabled=!in.gateEnabled && !in.castEnabled && !in.blinkEnabled;
        Unit* victim=unit->GetVictim();
        Player* victimPlayer=victim?victim->ToPlayer():nullptr;
        in.victimIsTank=victimPlayer && PlayerbotAI::IsTank(victimPlayer);
        in.x=unit->GetPositionX();
        in.y=unit->GetPositionY();
        DpsHoldKey const key(std::make_tuple(bot->GetMapId(),bot->GetInstanceId(),TortoiseBots::guid::Key(unit->GetGUID()),
            row->bossEntry,row->spellId,row->hpMin,row->hpMax));
        DpsHoldTrigger fired=DpsHoldTrigger::None;
        bool on=false;
        {
            std::lock_guard<std::mutex> lock(g_dpsHoldMutex);
            // States of a subject that left the fight are stale after ten minutes: drop them once a minute.
            static uint32 lastPruneMs=0;
            if (now-lastPruneMs>60000)
            {
                lastPruneMs=now;
                for (auto it=g_dpsHolds.begin();it!=g_dpsHolds.end();)
                    it=now-it->second.lastReadMs>kDpsHoldStaleMs?g_dpsHolds.erase(it):std::next(it);
            }
            DpsHoldState& state=g_dpsHolds[key];
            DpsHoldResetOnBossReset(state,unit->IsInCombat(),now);
            on=DpsHoldTick(state,in,now,&fired);
        }
        if (on)
        {
            held=true;
            if (trigger && fired!=DpsHoldTrigger::None) *trigger=fired;
        }
    }
    return held;
}

bool IsRangedOnlyHeld(PlayerbotAI* ai,Player* bot,Unit* unit,float* gapYdOut)
{
    if (!ai || !bot || !unit || !sPlayerbotAIConfig.dungeonRunRangedOnly) return false;
    float const gap=GetBossTactics().RangedOnlyGap(bot->GetMapId(),unit->GetEntry());
    bool const melee=!ai->IsRanged(bot) && !PlayerbotAI::IsHeal(bot);
    bool const ordered=!ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get().IsEmpty();
    float const measured=unit->GetPositionZ()-bot->GetPositionZ();
    if (gapYdOut) *gapYdOut=measured;
    return RangedOnlyHolds(melee,unit->GetPositionZ(),bot->GetPositionZ(),gap,ordered) &&
        ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT);
}

bool TankIgnoresTarget(PlayerbotAI* ai,Player* bot,Unit* target)
{
    if (!ai || !bot || !target || !PlayerbotAI::IsTank(bot)) return false;
    std::vector<std::uint32_t> const& bosses=GetBossTactics().TankIgnoreBosses(bot->GetMapId(),target->GetEntry());
    if (bosses.empty()) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    auto const engaged=[&fight,&target](std::uint32_t entry)
    {
        for (Unit* unit:fight.units)
        {
            if (unit->GetEntry()!=entry || !unit->IsAlive() || !unit->IsInCombat()) continue;
            Creature* creature=unit->ToCreature();
            if (creature && creature->IsInEvadeMode()) continue;
            if (target->GetDistance(unit)<=kBossTacticsEngageRange) return true;
        }
        return false;
    };
    return TankIgnoresUnit(true,bosses,engaged);
}

BossLinkedDeathScan ScanBossLinkedDeath(PlayerbotAI* ai,Player* bot)
{
    BossLinkedDeathScan scan;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunLinkedDeath ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return scan;
    BossTacticTable const& table=GetBossTactics();
    if (table.LinkedDeathGroups(bot->GetMapId()).empty()) return scan;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    LinkedDeathGroup group;
    bool found=false;
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::LinkedDeath) continue;
        if (FindLinkedDeathGroup(fight.rows,row->bossEntry,group)) { found=true;break; }
    }
    if (!found) return scan;
    scan.active=true;
    scan.groupId=group.groupId;
    scan.param=group.param;
    scan.anchor=group.bossEntry;
    scan.order=group.burnOrder;
    // The group's living units as the pick sees them: a grid search of the group's entries, never the bot's attacker
    // list, which a raid mark collapses to one entry.
    for (std::uint32_t entry:group.entries)
    {
        std::list<Creature*> creatures;
        Trinity::AllCreaturesOfEntryInRange check(bot,entry,kHoldKillRangeYd);
        Trinity::CreatureListSearcher<Trinity::AllCreaturesOfEntryInRange> searcher(bot,creatures,check);
        Cell::VisitGridObjects(bot,searcher,kHoldKillRangeYd);
        for (Creature* c:creatures)
        {
            if (!c || !c->IsAlive()) continue;
            LinkedMember member;
            member.guid=TortoiseBots::guid::Key(c->GetGUID());
            member.entry=c->GetEntry();
            member.hpPct=int(c->GetHealthPct());
            member.attackable=bot->IsValidAttackTarget(c) && !c->IsInEvadeMode();
            member.inCombat=c->IsInCombat();
            scan.members.push_back(member);
            scan.units.push_back(c);
        }
    }
    scan.released=LinkedDeathReleased(scan.param,scan.members);
    return scan;
}

Unit* FindBossLinkedDeath(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot) return nullptr;
    BossLinkedDeathScan const scan=ScanBossLinkedDeath(ai,bot);
    if (!scan.active || scan.released || scan.latched) return nullptr;
    int const pick=PickLinkedDeath(scan.param,scan.members);
    return pick<0?nullptr:scan.units[pick];
}

bool LiveBossAnchor(PlayerbotAI* ai,Player* bot,BossAnchorCircle& out)
{
    BossTacticRow const* row=LiveBossAnchorRow(ai,bot);
    if (!row) return false;
    out=AnchorCircleOf(*row,PlayerbotAI::IsTank(bot));
    return true;
}

const BossTacticRow* LiveBossAnchorRow(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot || !bot->IsInWorld() || !GetBossTactics().HasAnchorMap(bot->GetMapId())) return nullptr;
    if (!ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return nullptr;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::Anchor) continue;
        for (Unit* unit:fight.units)
        {
            if (unit->GetEntry()!=row->bossEntry || !unit->IsAlive() || !unit->IsInCombat()) continue;
            Creature* creature=unit->ToCreature();
            if (creature && creature->IsInEvadeMode()) continue;
            return row;
        }
    }
    return nullptr;
}

bool ClampMoveToBossAnchor(PlayerbotAI* ai,Player* bot,float& x,float& y,float& z)
{
    BossAnchorCircle circle;
    if (!LiveBossAnchor(ai,bot,circle)) return true;
    float cx=x,cy=y;
    if (!ClampToAnchor(circle,cx,cy)) return true;
    Map* map=bot->GetMap();
    float const floor=map?map->GetHeight(bot->GetPhaseShift(),cx,cy,circle.z+5.0f):INVALID_HEIGHT;
    if (!AnchorFloorOk(circle,floor>INVALID_HEIGHT,floor)) return false;
    x=cx;
    y=cy;
    z=floor;
    return true;
}

bool BossAnchorRefusesChase(PlayerbotAI* ai,Player* bot,Unit* unit,bool raidCircle)
{
    if (!unit) return false;
    BossTacticRow const* row=LiveBossAnchorRow(ai,bot);
    if (!row) return false;
    BossAnchorCircle const circle=raidCircle?AnchorCircleOf(*row,false):AnchorCircleOf(*row,PlayerbotAI::IsTank(bot));
    return !InsideAnchor(circle,unit->GetPositionX(),unit->GetPositionY());
}

bool BossAnchorOfBoss(std::uint32_t map,std::uint32_t bossEntry,bool tank,BossAnchorCircle& out)
{
    BossTacticTable const& table=GetBossTactics();
    if (!table.HasAnchorMap(map)) return false;
    const std::vector<BossTacticRow>* rows=table.Rows(map,bossEntry);
    if (!rows) return false;
    for (BossTacticRow const& row:*rows)
        if (row.kind==BossTacticKind::Anchor) { out=AnchorCircleOf(row,tank);return true; }
    return false;
}

HealReserveRead BossHealReserve(PlayerbotAI* ai,Player* bot,Unit*& boss)
{
    HealReserveRead out;
    boss=nullptr;
    if (!ai || !bot || !bot->IsInWorld() || !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT) ||
        !GetBossTactics().HasHealReserveMap(bot->GetMapId())) return out;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    std::vector<HealReserveRow> rows;
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::HealReserve)
            rows.push_back(HealReserveRow{row->param,row->windowSec,row->bossEntry});
    if (rows.empty()) return out;
    out=HealReservePick(rows,false,0);
    for (Unit* unit:fight.units)
        if (out.bossEntry && unit->GetEntry()==out.bossEntry) { boss=unit;break; }
    return out;
}

bool HealReserveTargetExempt(Unit* target,Unit* boss)
{
    if (!target) return false;
    Player* player=target->GetCharmerOrOwnerPlayerOrPlayerItself();
    if (player && PlayerbotAI::IsTank(player)) return true;
    return boss && boss->GetVictim()==target;
}

bool HealReserveRefusesTopUp(PlayerbotAI* ai,Player* bot,Unit* target,float effectiveHealthPct)
{
    if (!ai || !bot || !target || !sPlayerbotAIConfig.dungeonRunHealReserve || !PlayerbotAI::IsHeal(bot))
        return false;
    Unit* boss=nullptr;
    HealReserveRead const read=BossHealReserve(ai,bot,boss);
    if (!read.live) return false;
    std::uint8_t const manaPct=ai->GetAiObjectContext()->GetValue<std::uint8_t>("mana","self target")->Get();
    return HealReserveSkipsTopUp(true,read,manaPct,std::uint8_t(std::min<uint32>(100,sPlayerbotAIConfig.mediumMana)),
        effectiveHealthPct,float(sPlayerbotAIConfig.mediumHealth),float(sPlayerbotAIConfig.almostFullHealth),
        HealReserveTargetExempt(target,boss));
}

bool HealTopUpAllowedFor(PlayerbotAI* ai,Player* bot,Unit* target)
{
    if (!ai || !bot) return true;
    std::uint8_t const manaPct=ai->GetAiObjectContext()->GetValue<std::uint8_t>("mana","self target")->Get();
    std::uint8_t const mediumPct=std::uint8_t(std::min<uint32>(100,sPlayerbotAIConfig.mediumMana));
    if (!sPlayerbotAIConfig.dungeonRunHealReserve || !PlayerbotAI::IsHeal(bot) || !target) return manaPct>=mediumPct;
    Unit* boss=nullptr;
    HealReserveRead const read=BossHealReserve(ai,bot,boss);
    if (!read.live) return manaPct>=mediumPct;
    return HealTopUpAllowedAtHealth(true,read,manaPct,mediumPct,EffectiveHealHealthPct(ai,target),
        float(sPlayerbotAIConfig.mediumHealth),float(sPlayerbotAIConfig.almostFullHealth),
        HealReserveTargetExempt(target,boss));
}

namespace
{
std::uint32_t SpellSchoolIndex(SpellInfo const* info)
{
    if (!info) return 0;
    std::uint32_t const mask=info->SchoolMask;
    if (mask==0 || (mask&(mask-1))!=0) return 0;
    for (std::uint32_t school=0;school<MAX_SPELL_SCHOOL;++school)
        if (mask==(1u<<school)) return school;
    return 0;
}
}

ProtectionPotion BossRowProtectionPotion(PlayerbotAI* ai,Player* bot)
{
    if (!sPlayerbotAIConfig.dungeonRunBossProtectionPotion) return kNoProtectionPotion;
    if (!ai || !bot || !bot->IsInWorld() || !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT) ||
        !GetBossTactics().HasSpreadMap(bot->GetMapId())) return kNoProtectionPotion;
    std::uint8_t const roleBit=PotionRoleBit(PlayerbotAI::IsTank(bot),PlayerbotAI::IsHeal(bot),ai->IsRanged(bot));
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::Spread || row->spellId==0) continue;
        SpellInfo const* spell=sSpellMgr->GetSpellInfo(row->spellId,DIFFICULTY_NONE);
        ProtectionPotion const potion=SpreadRowPotion(true,SpellSchoolIndex(spell),row->priority,roleBit);
        if (potion.itemId) return potion;
    }
    return kNoProtectionPotion;
}

bool TauntRefusedByGate(PlayerbotAI* ai,Player* bot,Unit* target,const char*)
{
    if (!ai || !bot || !target) return false;
    if (TankPostReservesSubject(ai,bot,target)) return true;
    if (!sPlayerbotAIConfig.dungeonRunTauntGate) return false;
    std::uint32_t const requiredAura=GetBossTactics().RequiredAura(bot->GetMapId(),target->GetEntry());
    bool const botHasAura=requiredAura!=0 && bot->HasAura(requiredAura);
    bool holdsBoss=false;
    if (botHasAura)
    {
        for (ObjectGuid const& guid:ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("attackers")->Get())
        {
            Unit* attacker=ai->GetUnit(guid);
            if (!attacker || attacker==target || !attacker->IsAlive() || attacker->GetVictim()!=bot) continue;
            if (GetBossTactics().Rows(bot->GetMapId(),attacker->GetEntry())) { holdsBoss=true;break; }
        }
    }
    return TauntGateFor(true,requiredAura,botHasAura,TargetTauntImmune(target),holdsBoss)!=TauntGate::Allow;
}


namespace
{
constexpr float kDispelSafetyYd = 30.0f;

void AddDispelType(std::vector<std::uint32_t>& out,int32 type)
{
    if (type<0)
    {
        for (int32 t=DISPEL_MAGIC;t<=DISPEL_POISON;++t) AddDispelType(out,t);
        return;
    }
    if (type==DISPEL_NONE || std::find(out.begin(),out.end(),std::uint32_t(type))!=out.end()) return;
    out.push_back(std::uint32_t(type));
}

// The dispel types a spell removes, read from its effects; a periodic trigger is followed one step so a cleansing
// totem's passive aura yields the type its pulse removes.
void CollectSpellDispelTypes(SpellInfo const* info,std::vector<std::uint32_t>& out,int depth=0)
{
    if (!info) return;
    for (SpellEffectInfo const& effect:info->GetEffects())
    {
        if (effect.Effect==SPELL_EFFECT_DISPEL) AddDispelType(out,effect.MiscValue);
        else if (depth==0 && effect.ApplyAuraName==SPELL_AURA_PERIODIC_TRIGGER_SPELL)
            CollectSpellDispelTypes(sSpellMgr->GetSpellInfo(effect.TriggerSpell,DIFFICULTY_NONE),out,depth+1);
    }
}

ActiveBossRows DispelRowsOf(BossTacticsFight const& fight)
{
    ActiveBossRows rows;
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::DispelPriority) rows.push_back(row);
    return rows;
}

std::vector<Unit*> DispelSweepMembers(Player* bot)
{
    std::vector<Unit*> members;
    members.push_back(bot);
    auto addPet=[&](Player* owner)
    {
        Pet* pet=owner?owner->GetPet():nullptr;
        if (pet && pet->IsAlive() && pet->GetMapId()==bot->GetMapId())
            members.push_back(pet);
    };
    addPet(bot);
    Group* group=bot->GetGroup();
    if (!group) return members;
    for (Player* member:LiveGroupMembers(group))
    {
        if (!member || member==bot || !member->IsAlive() || member->GetMapId()!=bot->GetMapId()) continue;
        members.push_back(member);
        addPet(member);
    }
    return members;
}
}

void CollectDispelAuras(Unit* member,std::uint32_t dispelType,std::vector<AuraOnMember>& out)
{
    if (!member) return;
    for (auto const& held:member->GetOwnedAuras())
    {
        Aura* aura=held.second;
        SpellInfo const* info=aura?aura->GetSpellInfo():nullptr;
        if (info && info->Dispel==dispelType)
            out.push_back(AuraOnMember{info->Id,dispelType});
    }
}

void CollectAllDispelAuras(Unit* member,std::vector<AuraOnMember>& out)
{
    if (!member) return;
    for (auto const& held:member->GetOwnedAuras())
    {
        Aura* aura=held.second;
        SpellInfo const* info=aura?aura->GetSpellInfo():nullptr;
        if (info && info->Dispel!=DISPEL_NONE)
            out.push_back(AuraOnMember{info->Id,info->Dispel});
    }
}

float NearestGroupMemberYd(Unit* member)
{
    if (!member) return std::numeric_limits<float>::max();
    Player* carrier=member->GetCharmerOrOwnerPlayerOrPlayerItself();
    if (!carrier || !carrier->GetGroup()) return std::numeric_limits<float>::max();
    float nearest=std::numeric_limits<float>::max();
    for (Player* other:LiveGroupMembers(carrier->GetGroup()))
    {
        if (!other || other==member || !other->IsAlive() || other->GetMapId()!=member->GetMapId()) continue;
        nearest=std::min(nearest,member->GetDistance2d(other));
    }
    return nearest;
}

DispelVerdict DispelMemberState(Unit* member,std::uint32_t dispelType,ActiveBossRows const& rows,
    float defaultClearYd,float* allyYdOut)
{
    std::vector<AuraOnMember> auras;
    CollectDispelAuras(member,dispelType,auras);
    float const allyYd=DispelNeedsAllyDistance(rows,auras)?NearestGroupMemberYd(member)
                                                         :std::numeric_limits<float>::max();
    if (allyYdOut) *allyYdOut=allyYd;
    return DispelMemberVerdict(rows,auras,dispelType,allyYd,defaultClearYd);
}

bool SweepBossDispelCures(PlayerbotAI* ai,Player* bot,bool apply)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunAuraTactics) return false;
    if (!GetBossTactics().HasDispelMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return false;
    ActiveBossRows const rows=DispelRowsOf(ScanBossTactics(ai,bot));
    if (rows.empty()) return false;
    float const defaultClearYd=sPlayerbotAIConfig.bombRunoutDistance;
    bool swept=false;
    for (Unit* member:DispelSweepMembers(bot))
    {
        std::vector<Aura*> doomed;
        for (auto const& held:member->GetOwnedAuras())
        {
            Aura* aura=held.second;
            SpellInfo const* info=aura?aura->GetSpellInfo():nullptr;
            if (!info) continue;
            std::vector<std::uint32_t> types;
            CollectSpellDispelTypes(info,types);
            if (types.empty()) continue;
            Player* casterPlayer=aura->GetCaster()?aura->GetCaster()->GetCharmerOrOwnerPlayerOrPlayerItself():nullptr;
            if (!casterPlayer || !GET_PLAYERBOT_AI(casterPlayer)) continue;
            for (std::uint32_t type:types)
            {
                DispelVerdict const verdict=DispelMemberState(member,type,rows,defaultClearYd);
                // The aura that decided is the protected one itself: never remove that.
                if (!verdict.excluded || verdict.auraId==info->Id) continue;
                doomed.push_back(aura);
                break;
            }
        }
        for (Aura* aura:doomed)
        {
            if (apply) aura->Remove(AURA_REMOVE_BY_CANCEL);
            swept=true;
        }
    }
    // A shaman's cleansing totems would strip the same protected auras on their next pulse: take every totem down while
    // one is protected. The core keeps no per-totem dispel type in this build, so the raid's safety radius is the test.
    if (bot->GetClass()==CLASS_SHAMAN)
    {
        bool protectedNear=false;
        for (Unit* member:DispelSweepMembers(bot))
        {
            std::vector<AuraOnMember> auras;
            CollectAllDispelAuras(member,auras);
            float const allyYd=DispelNeedsAllyDistance(rows,auras)?NearestGroupMemberYd(member)
                                                                 :std::numeric_limits<float>::max();
            for (AuraOnMember const& aura:auras)
            {
                DispelVerdict const verdict=DispelMemberVerdict(rows,{aura},aura.dispelType,allyYd,defaultClearYd);
                if (verdict.excluded && member->GetDistance2d(bot)<=kDispelSafetyYd) { protectedNear=true;break; }
            }
            if (protectedNear) break;
        }
        if (protectedNear)
        {
            if (apply) bot->UnsummonAllTotems();
            swept=true;
        }
    }
    return swept;
}

bool DispelCastBlocked(PlayerbotAI* ai,Unit* target,std::uint32_t spellId)
{
    if (!ai || !target || !sPlayerbotAIConfig.dungeonRunAuraTactics) return false;
    Player* bot=ai->GetBot();
    if (!bot || !GetBossTactics().HasDispelMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return false;
    ActiveBossRows const rows=DispelRowsOf(ScanBossTactics(ai,bot));
    if (rows.empty()) return false;
    std::vector<std::uint32_t> types;
    CollectSpellDispelTypes(sSpellMgr->GetSpellInfo(spellId,DIFFICULTY_NONE),types);
    if (types.empty()) return false;
    DispelTargetKind kind=DispelTargetKind::Unknown;
    if (target==bot) kind=DispelTargetKind::Self;
    else
    {
        Player* owner=target->GetCharmerOrOwnerPlayerOrPlayerItself();
        if (owner && owner->GetGroup() && bot->GetGroup()==owner->GetGroup())
            kind=target->ToPlayer()?DispelTargetKind::GroupMember:DispelTargetKind::GroupPet;
    }
    std::vector<AuraOnMember> auras;
    CollectAllDispelAuras(target,auras);
    float const allyYd=DispelNeedsAllyDistance(rows,auras)?NearestGroupMemberYd(target)
                                                         :std::numeric_limits<float>::max();
    DispelVerdict const verdict=DispelCastVerdict(kind,rows,auras,types,allyYd,
        sPlayerbotAIConfig.bombRunoutDistance);
    return verdict.excluded;
}

bool BossTacticsDispelSweepAction::Execute(Event&)
{
    return SweepBossDispelCures(ai,bot,true);
}

bool BossTacticsDispelSweepTrigger::IsActive()
{
    return SweepBossDispelCures(ai,bot,false);
}

namespace
{
std::mutex g_freezeMutex;
struct FreezeEpisode { uint32 aura=0; uint32 startMs=0; bool stopped=false; };
std::map<uint64,FreezeEpisode> g_freezeEpisodes;

bool IsBattleDpsBot(Player* bot)
{
    return bot && !PlayerbotAI::IsTank(bot) && !PlayerbotAI::IsHeal(bot);
}

Unit* CurrentTarget(PlayerbotAI* ai)
{
    return ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
}

bool HasExplicitOrder(PlayerbotAI* ai)
{
    return !ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get().IsEmpty();
}

void DropTarget(PlayerbotAI* ai,Player* bot)
{
    ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Set(nullptr);
    ai->GetAiObjectContext()->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
    bot->AttackStop();
}

Unit* NearestUnheld(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight,Unit* skip)
{
    Unit* best=nullptr;
    float bestYd=0.0f;
    for (Unit* unit:fight.units)
    {
        if (unit==skip || !unit->IsAlive() || !bot->IsValidAttackTarget(unit)) continue;
        if (KillHeld(fight.rows,unit->GetEntry(),[ai](std::uint32_t entry){return HoldKillBlockers(ai,entry);})) continue;
        float const yd=bot->GetDistance(unit);
        if (yd>kBossTacticsEngageRange) continue;
        if (!best || yd<bestYd) { best=unit;bestYd=yd; }
    }
    return best;
}
}

Unit* FindBossHoldKill(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    if (!ai || !bot || !IsBattleDpsBot(bot) || HasExplicitOrder(ai)) return nullptr;
    Unit* current=CurrentTarget(ai);
    if (!current) return nullptr;
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::HoldKill && row->bossEntry==current->GetEntry() &&
            HoldKillBlockers(ai,row->targetEntry)>row->priority) return current;
    return nullptr;
}

std::uint32_t FreezeAuraOnBot(PlayerbotAI*,Player* bot,BossTacticsFight const& fight)
{
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::FreezeOnAura && bot->HasAura(row->spellId)) return row->spellId;
    return 0;
}

void FreezeEpisodeTick(PlayerbotAI*,Player* bot,std::uint32_t aura)
{
    if (!bot) return;
    if (!aura)
    {
        std::lock_guard<std::mutex> lock(g_freezeMutex);
        g_freezeEpisodes.erase(TortoiseBots::guid::Key(bot->GetGUID()));
        return;
    }
    std::lock_guard<std::mutex> lock(g_freezeMutex);
    FreezeEpisode& episode=g_freezeEpisodes[TortoiseBots::guid::Key(bot->GetGUID())];
    if (episode.aura!=aura)
    {
        episode.aura=aura;
        episode.startMs=NowMs();
        episode.stopped=false;
    }
}

bool FreezeStopDue(PlayerbotAI*,Player* bot,std::uint32_t aura)
{
    std::lock_guard<std::mutex> lock(g_freezeMutex);
    FreezeEpisode& episode=g_freezeEpisodes[TortoiseBots::guid::Key(bot->GetGUID())];
    if (episode.aura!=aura) { episode.aura=aura;episode.startMs=NowMs();episode.stopped=false; }
    if (episode.stopped) return false;
    episode.stopped=true;
    return true;
}

BossTacticRow const* ActiveFleeRow(PlayerbotAI*,Player* bot,BossTacticsFight const& fight)
{
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::FleeOnAura && bot->HasAura(row->spellId)) return row;
    return nullptr;
}

bool FleeRowListsAura(PlayerbotAI* ai,Player* bot,std::uint32_t spellId)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunAuraTactics) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::FleeOnAura && row->spellId==spellId) return true;
    return false;
}

Unit* FindBossCarrierPick(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot) return nullptr;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    Unit* best=nullptr;
    float bestYd=0.0f;
    for (BossTacticRow const* row:fight.rows)
    {
        if (!CarrierKillFirstRow(*row) || !row->targetEntry) continue;
        for (Unit* unit:fight.units)
        {
            if (unit->GetEntry()!=row->targetEntry || !unit->IsAlive() || !bot->IsValidAttackTarget(unit)) continue;
            float const yd=bot->GetDistance(unit);
            if (yd>kBossTacticsEngageRange) continue;
            if (!best || yd<bestYd) { best=unit;bestYd=yd; }
        }
    }
    return best;
}

Unit* FindBossCarrierStrikePick(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    if (!ai || !bot || !HasCarrierKillFirstRow(fight.rows)) return nullptr;
    if (!sPlayerbotAIConfig.dungeonRunCarrierStrike || !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT))
        return nullptr;
    Unit* best=nullptr;
    float bestYd=0.0f;
    for (BossTacticRow const* row:fight.rows)
    {
        if (!CarrierKillFirstRow(*row) || !row->targetEntry) continue;
        for (Unit* unit:fight.units)
        {
            if (unit->GetEntry()!=row->targetEntry || !unit->IsAlive() || !bot->IsValidAttackTarget(unit)) continue;
            float const yd=bot->GetDistance(unit);
            if (yd>kBossTacticsEngageRange) continue;
            if (!best || yd<bestYd) { best=unit;bestYd=yd; }
        }
    }
    return best;
}

bool CarriesAuraGatedKillFirst(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
        if (CarrierKillFirstRow(*row) && bot->HasAura(row->botAura)) return true;
    return false;
}

bool BossTacticsHoldKillAction::Execute(Event&)
{
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    Unit* held=FindBossHoldKill(ai,bot,fight);
    if (!held) return false;
    if (Unit* pick=FindBossKillFirst(ai,bot,fight))
        if (pick!=held) return Attack(bot,pick);
    if (Unit* pick=NearestUnheld(ai,bot,fight,held)) return Attack(bot,pick);
    DropTarget(ai,bot);
    return true;
}

bool BossTacticsDpsHoldAction::Execute(Event&)
{
    Unit* current=CurrentTarget(ai);
    if (!current || !IsDpsHeld(ai,bot,current)) return false;
    if (Unit* pick=FindBossKillFirst(ai,bot,ScanBossTactics(ai,bot)))
        if (pick!=current) return Attack(bot,pick);
    DropTarget(ai,bot);
    return true;
}

bool BossTacticsLinkedDeathAction::Execute(Event&)
{
    Unit* pick=FindBossLinkedDeath(ai,bot);
    if (!pick || CurrentTarget(ai)==pick) return false;
    return Attack(bot,pick);
}

bool BossTacticsRangedOnlyAction::Execute(Event&)
{
    Unit* current=CurrentTarget(ai);
    if (!current || !IsRangedOnlyHeld(ai,bot,current)) return false;
    if (Unit* pick=FindBossKillFirst(ai,bot,ScanBossTactics(ai,bot)))
        if (pick!=current) return Attack(bot,pick);
    if (Unit* pick=NearestUnheld(ai,bot,ScanBossTactics(ai,bot),current)) return Attack(bot,pick);
    DropTarget(ai,bot);
    return true;
}

bool BossTacticsCarrierStrikeAction::Execute(Event&)
{
    Unit* shade=FindBossCarrierStrikePick(ai,bot,ScanBossTactics(ai,bot));
    if (!shade) return false;
    if (PlayerbotAI::IsHeal(bot))
        for (char const* name:CarrierStrikeSpells(bot->GetClass()))
            if (ai->CanCastSpell(std::string(name),shade))
                return ai->CastSpell(std::string(name),shade);
    return Attack(bot,shade);
}

bool BossTacticsFreezeAction::Execute(Event&)
{
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    uint32 const aura=FreezeAuraOnBot(ai,bot,fight);
    if (!aura) return false;
    FreezeEpisodeTick(ai,bot,aura);
    bool const lostControl=bot->HasUnitState(UNIT_STAT_NO_FREE_MOVE);
    bool const rising=!lostControl && FreezeStopDue(ai,bot,aura);
    bool const splineFinalized=bot->movespline->Finalized();
    FreezeStill const still=FreezeStillTick(rising,lostControl,
        bot->GetMotionMaster()->GetCurrentMovementGeneratorType()==IDLE_MOTION_TYPE,splineFinalized);
    if (still.attackStop) { bot->AttackStop();bot->CastStop(); }
    if (still.dropGenerator) { bot->GetMotionMaster()->Clear();bot->GetMotionMaster()->MoveIdle(); }
    if (still.stopSpline) ai->StopMoving();
    return true;
}

bool BossTacticsFleeAction::Execute(Event&)
{
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    BossTacticRow const* row=ActiveFleeRow(ai,bot,fight);
    if (!row) return false;
    bool const toTank=row->mode==TacticMode::ToTank;
    float const radius=row->param>0.0f?row->param:(toTank?5.0f:sPlayerbotAIConfig.bombRunoutDistance);
    if (toTank)
    {
        if (PlayerbotAI::IsTank(bot)) return false;
        Player* tank=GetRaidTankRoles(ai).MainTank();
        if (!tank || tank==bot || !tank->IsAlive() || tank->GetMapId()!=bot->GetMapId()) return false;
        if (bot->GetDistance2d(tank)<=radius) return false;
        return MoveTo(tank,radius);
    }
    return RunOutFromGroup(*this,ai,bot,radius,true);
}

bool BossTacticsInterruptAction::Execute(Event&)
{
    auto pick=FindBossInterrupt(ai,bot,ScanBossTactics(ai,bot));
    if (!pick.caster || !ai->CanCastSpell(std::string(pick.spell),pick.caster) || !ai->CastSpell(std::string(pick.spell),pick.caster)) return false;
    Note(bot,"interrupt",pick.caster);return true;
}
bool BossTacticsKillFirstAction::Execute(Event&)
{
    Unit* pick=FindBossKillFirst(ai,bot,ScanBossTactics(ai,bot));
    if (!pick || (!Engaged(bot,pick) && !PassiveKillFirstTarget(ai,bot,pick))) return false;
    if (!Attack(ai->GetMaster()?ai->GetMaster():bot,pick,100,true)) return false;
    Note(bot,"kill-first",pick);return true;
}
namespace
{
char const* const kFrontStepFailedPark="boss front step failed";
char const* const kAvoidCastFailedPark="boss avoid cast failed";
}
bool BossTacticsStepBehindAction::isPossible() { return Ready(ai,bot) && ai->CanMove(); }
bool BossTacticsStepBehindAction::Execute(Event&)
{
    Unit* boss=FindBossFrontDanger(ai,bot,ScanBossTactics(ai,bot));
    if (!boss) return false;
    float radius=std::max(3.f,bot->GetExactDist2d(boss));
    // A cast or an escape spline still running is not a refused flank: try again next update, the claim stays.
    if (CheckedMove(ai).Busy()) return false;
    for (float side:{1.f,-1.f})
    {
        float angle=boss->GetOrientation()+side*1.9f;
        CheckedMove move(ai);
        if (move.Run(boss->GetPositionX()+radius*std::cos(angle),boss->GetPositionY()+radius*std::sin(angle),bot->GetPositionZ()))
        { Note(bot,"behind",boss);return true; }
    }
    // Both flanks refused: the frontal claim on the movement owner rests a few seconds, so a seat (or the reach) can
    // move the bot out instead of the owner holding it in the cone (BossMovementOwnerPolicy.h EscapeClaims).
    ai->GetAiObjectContext()->GetValue<time_t>("manual time",kFrontStepFailedPark)->Set(time(nullptr)+kEscapeRestSec);
    return false;
}
bool BossTacticsAvoidCastAction::isUseful() { return FindBossCastDanger(ai,bot,ScanBossTactics(ai,bot)).caster!=nullptr; }
bool BossTacticsAvoidCastAction::isPossible() { return Ready(ai,bot) && ai->CanMove(); }
bool BossTacticsAvoidCastAction::Execute(Event&)
{
    auto danger=FindBossCastDanger(ai,bot,ScanBossTactics(ai,bot));
    if (!danger.caster) return false;
    float angle=std::atan2(bot->GetPositionY()-danger.caster->GetPositionY(),bot->GetPositionX()-danger.caster->GetPositionX());
    CheckedMove move(ai);
    // A cast or a running spline is "not now", not a refused route: the claim stays and the next update retries.
    if (move.Busy()) return false;
    if (!move.Run(danger.caster->GetPositionX()+(danger.radius+3)*std::cos(angle),danger.caster->GetPositionY()+(danger.radius+3)*std::sin(angle),bot->GetPositionZ()))
    {
        // The one radial route is refused (a wall, a ledge): the cast-danger claim rests, so the seat or the reach,
        // held below it, can take the bot out instead (BossMovementOwnerPolicy.h EscapeClaims).
        ai->GetAiObjectContext()->GetValue<time_t>("manual time",kAvoidCastFailedPark)->Set(time(nullptr)+kEscapeRestSec);
        return false;
    }
    Note(bot,"avoid-cast",danger.caster);return true;
}
bool BossTacticsStandAction::isPossible() { return Ready(ai,bot) && ai->CanMove(); }
// The row's cloud wherever it stands, not just on the bot: DynamicObject::BindToCaster registers the cloud on its
// caster (the spore), so bot->GetDynObject can never see a spore-created cloud. The seek read and the gather
// ownership read share this bounded grid search around the bot.
static DynamicObject* BossSeekCloud(PlayerbotAI* ai,Player* bot,std::uint32_t spellId,float rangeYd)
{
    if (!ai || !bot || spellId==0 || rangeYd<=0.0f) return nullptr;
    std::list<WorldObject*> found;
    struct SpellCloudCheck
    {
        std::uint32_t spell=0;
        bool operator()(WorldObject* obj) const
        {
            DynamicObject* cloud=obj?obj->ToDynObject():nullptr;
            return cloud && cloud->IsInWorld() && cloud->GetSpellId()==spell;
        }
    };
    SpellCloudCheck check;
    check.spell=spellId;
    Trinity::WorldObjectListSearcher<SpellCloudCheck> searcher(bot,found,check);
    Cell::VisitGridObjects(bot,searcher,rangeYd);
    DynamicObject* best=nullptr;
    float bestDist=0.0f;
    for (WorldObject* obj:found)
    {
        DynamicObject* cloud=obj?obj->ToDynObject():nullptr;
        if (!cloud) continue;
        float const dist=bot->GetDistance2d(cloud);
        if (!best || dist<bestDist) { best=cloud;bestDist=dist; }
    }
    return best;
}
bool BossTacticsStandAction::Execute(Event&)
{
    if (MoverYields(ai,bot,BossMover::Stand)) return false;
    auto seat=FindBossStand(ai,bot);
    if (!seat.valid || StandArrived(bot->GetPositionX(),bot->GetPositionY(),seat.x,seat.y)) return false;
    Unit* boss=nullptr;
    if (PlayerbotAI::IsTank(bot))
    {
        for (Unit* unit:ScanBossTactics(ai,bot).units)
            if (unit->GetVictim()==bot && GetBossStands().Rows(bot->GetMapId(),unit->GetEntry())) { boss=unit;break; }
        if (!boss || !bot->IsWithinMeleeRange(boss)) return false;
        float length=std::hypot(seat.x-bot->GetPositionX(),seat.y-bot->GetPositionY());
        if (length>3) { seat.x=bot->GetPositionX()+(seat.x-bot->GetPositionX())*3/length;seat.y=bot->GetPositionY()+(seat.y-bot->GetPositionY())*3/length;seat.z=bot->GetPositionZ(); }
    }
    CheckedMove move(ai);
    bool moved=move.Run(seat.x,seat.y,seat.z,boss);
    std::uint64_t const self=GuidKeyCompat(bot->GetGUID());
    StandMemory memory;
    ReadStandMemory(self,memory);
    if (moved) StandNoteMoveSuccess(memory.failure);
    else StandNoteMoveFailure(memory.failure,seat.x,seat.y);
    WriteStandMemory(self,&memory.hold,&memory.failure);
    if (!moved) return false;
    Note(bot,"stand",boss);return true;
}
bool BossTacticsHoldKillTrigger::IsActive()
{
    return FindBossHoldKill(ai,bot,ScanBossTactics(ai,bot))!=nullptr;
}

bool BossTacticsDpsHoldTrigger::IsActive()
{
    Unit* current=CurrentTarget(ai);
    return current!=nullptr && IsDpsHeld(ai,bot,current);
}

bool BossTacticsLinkedDeathTrigger::IsActive()
{
    Unit* pick=FindBossLinkedDeath(ai,bot);
    return pick!=nullptr && CurrentTarget(ai)!=pick;
}

bool BossTacticsRangedOnlyTrigger::IsActive()
{
    Unit* current=CurrentTarget(ai);
    return current!=nullptr && IsRangedOnlyHeld(ai,bot,current);
}

bool BossTacticsCarrierStrikeTrigger::IsActive()
{
    Unit* pick=FindBossCarrierStrikePick(ai,bot,ScanBossTactics(ai,bot));
    return pick!=nullptr && CurrentTarget(ai)!=pick;
}

bool BossTacticsFreezeTrigger::IsActive()
{
    return FreezeAuraOnBot(ai,bot,ScanBossTactics(ai,bot))!=0;
}

bool BossTacticsFleeTrigger::IsActive()
{
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    BossTacticRow const* row=ActiveFleeRow(ai,bot,fight);
    if (!row) return false;
    if (row->mode==TacticMode::ToTank)
    {
        if (PlayerbotAI::IsTank(bot)) return false;
        Player* tank=GetRaidTankRoles(ai).MainTank();
        if (!tank || tank==bot || !tank->IsAlive() || tank->GetMapId()!=bot->GetMapId()) return false;
        float const radius=row->param>0.0f?row->param:5.0f;
        return bot->GetDistance2d(tank)>radius;
    }
    float const radius=row->param>0.0f?row->param:sPlayerbotAIConfig.bombRunoutDistance;
    Group* group=bot->GetGroup();
    if (!group) return false;
    for (Player* member:LiveGroupMembers(group))
    {
        if (!member || member==bot || !member->IsAlive() || member->GetMapId()!=bot->GetMapId()) continue;
        if (bot->GetDistance2d(member)<radius) return true;
    }
    return false;
}

bool BossCanBurnMana(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot || PlayerbotAI::IsTank(bot) || (PlayerbotAI::IsHeal(bot) && bot->GetClass()!=CLASS_PRIEST))
        return false;
    return ai->HasSpell("mana burn") || ai->HasSpell("drain mana") || ai->HasSpell("viper sting");
}

int BossBurnManaRank(PlayerbotAI* ai,Player* bot,Unit* boss)
{
    if (!BossCanBurnMana(ai,bot)) return -1;
    char const* spell=BossBurnManaSpell(ai,boss);
    if (!spell) return -1;
    std::vector<BurnManaCandidate> members;
    auto add=[&](PlayerbotAI* memberAi,Player* member)
    {
        if (!memberAi || !member) return;
        bool const runs=memberAi->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT);
        bool const can=runs && BossCanBurnMana(memberAi,member) &&
            memberAi->CanCastSpell(std::string(spell),boss);
        BurnManaCandidate candidate;
        candidate.guid=TortoiseBots::guid::Key(member->GetGUID());
        candidate.runsBossTactics=runs;
        candidate.canBurnNow=can;
        members.push_back(candidate);
    };
    add(ai,bot);
    Group* group=bot->GetGroup();
    if (group)
        for (Player* member:LiveGroupMembers(group))
            if (member && member!=bot) add(GET_PLAYERBOT_AI(member),member);
    return BurnManaRank(members.data(),members.size(),TortoiseBots::guid::Key(bot->GetGUID()),true,true);
}

char const* BossBurnManaSpell(PlayerbotAI* ai,Unit* boss)
{
    if (!ai || !boss) return nullptr;
    for (char const* name:{"drain mana","mana burn","viper sting"})
    {
        if (!ai->HasSpell(name)) continue;
        if (std::string(name)=="viper sting")
        {
            uint32 const aura=ai->GetAiObjectContext()->GetValue<uint32>("spell id","viper sting")->Get();
            if (aura && boss->HasAura(aura)) continue;
        }
        if (ai->CanCastSpell(std::string(name),boss)) return name;
    }
    return nullptr;
}

Unit* FindBossBurnMana(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight,int* manaPctOut)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunBurnMana || !BossCanBurnMana(ai,bot)) return nullptr;
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::BurnMana) continue;
        for (Unit* unit:fight.units)
        {
            if (unit->GetEntry()!=row->bossEntry || !unit->IsAlive() || !unit->IsInCombat()) continue;
            int const manaPct=int(unit->GetPowerPct(POWER_MANA));
            if (manaPctOut) *manaPctOut=manaPct;
            if (unit->HasAura(kStonePhaseAura)) continue;
            int const rank=BossBurnManaRank(ai,bot,unit);
            if (BurnManaWanted(float(manaPct),row->param,true,rank,int(row->priority),false)) return unit;
        }
    }
    return nullptr;
}

bool BossTacticsBurnManaAction::Execute(Event&)
{
    Unit* boss=FindBossBurnMana(ai,bot,ScanBossTactics(ai,bot));
    if (!boss) return false;
    char const* spell=BossBurnManaSpell(ai,boss);
    return spell && ai->CastSpell(std::string(spell),boss);
}

bool BossTacticsBurnManaTrigger::IsActive()
{
    return FindBossBurnMana(ai,bot,ScanBossTactics(ai,bot))!=nullptr;
}

namespace
{
struct TankSwapRecord { uint32 atMs=0; uint64 fromGuid=0; uint64 toGuid=0; };
using TankSwapKey=std::tuple<uint32,uint64,uint32>;
std::mutex g_tankSwapMutex;
std::map<TankSwapKey,TankSwapRecord> g_tankSwapRecords;

int AuraStacksOf(Unit* unit,std::uint32_t spellId)
{
    Aura* aura=unit?unit->GetAura(spellId):nullptr;
    return aura?int(aura->GetStackAmount()):0;
}

char const* TauntSpellFor(PlayerbotAI* ai,Unit* target)
{
    if (!ai || !target) return nullptr;
    for (char const* name:{"taunt","growl","hand of reckoning"})
    {
        if (!ai->HasSpell(name)) continue;
        if (ai->CanCastSpell(std::string(name),target)) return name;
    }
    return nullptr;
}
}

bool TankSwapHoldsTank(Player* bot,Unit* boss,BossTacticRow const& row,int stacks)
{
    if (!bot || !boss || stacks<=0) return false;
    auto const key=TankSwapKey(boss->GetInstanceId(),TortoiseBots::guid::Key(boss->GetGUID()),row.spellId);
    std::lock_guard<std::mutex> lock(g_tankSwapMutex);
    auto const it=g_tankSwapRecords.find(key);
    if (it==g_tankSwapRecords.end()) return false;
    TankSwapRecord const& record=it->second;
    if (record.fromGuid!=TortoiseBots::guid::Key(bot->GetGUID())) return false;
    if (NowMs()-record.atMs>=kTankSwapStandDownMs) return false;
    Unit* victim=boss->GetVictim();
    return victim && TortoiseBots::guid::Key(victim->GetGUID())==record.toGuid;
}

Unit* TankSwapStandDownBoss(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunTankSwap) return nullptr;
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::SwapOnAura) continue;
        for (Unit* unit:fight.units)
            if (unit->GetEntry()==row->bossEntry && unit->IsAlive() && unit->IsInCombat() &&
                (unit->GetVictim()==bot || CurrentTarget(ai)==unit) &&
                TankSwapHoldsTank(bot,unit,*row,AuraStacksOf(bot,row->spellId))) return unit;
    }
    return nullptr;
}

namespace
{
Unit* StandDownBossCached(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    // The hold multiplier runs for every action candidate on every tick: read the stand-down once per bot and update.
    static thread_local std::uint64_t cachedBot=0;
    static thread_local std::uint32_t cachedTick=0;
    static thread_local Unit* cachedBoss=nullptr;
    std::uint64_t const self=TortoiseBots::guid::Key(bot->GetGUID());
    std::uint32_t const tick=ai->UpdateTick();
    if (self==cachedBot && tick==cachedTick) return cachedBoss;
    cachedBot=self;
    cachedTick=tick;
    cachedBoss=TankSwapStandDownBoss(ai,bot,fight);
    return cachedBoss;
}
}

BossTankSwapTask FindBossTankSwap(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    BossTankSwapTask task;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunTankSwap || !PlayerbotAI::IsTank(bot)) return task;
    RaidTankRoles const roles=GetRaidTankRoles(ai);
    if (roles.tanks.size()<2 || roles.botIndex<0) return task;
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::SwapOnAura) continue;
        for (Unit* boss:fight.units)
        {
            if (boss->GetEntry()!=row->bossEntry || !boss->IsAlive() || !boss->IsInCombat()) continue;
            Unit* victim=boss->GetVictim();
            Player* victimPlayer=victim?victim->ToPlayer():nullptr;
            if (!victimPlayer) continue;
            int victimIndex=-1;
            for (std::size_t i=0;i<roles.tanks.size();++i)
                if (roles.tanks[i]==victimPlayer) { victimIndex=int(i);break; }
            if (victimIndex<0) continue;
            int const victimStacks=AuraStacksOf(victimPlayer,row->spellId);
            if (victimStacks<int(row->priority)) continue;
            std::vector<int> stacks;
            std::vector<bool> alive,inRange,canTaunt;
            for (Player* tank:roles.tanks)
            {
                PlayerbotAI* tankAi=GET_PLAYERBOT_AI(tank);
                stacks.push_back(AuraStacksOf(tank,row->spellId));
                alive.push_back(tank && tank->IsAlive() && tank->GetMapId()==bot->GetMapId());
                inRange.push_back(tank && tank->IsWithinMeleeRange(boss));
                canTaunt.push_back(tankAi && TauntSpellFor(tankAi,boss)!=nullptr);
            }
            int const wanted=TankSwapWanted(victimIndex,victimStacks,int(row->priority),stacks,alive,inRange,canTaunt);
            if (wanted!=roles.botIndex) continue;
            if (TankSwapHoldsTank(bot,boss,*row,victimStacks)) continue;
            task.valid=true;
            task.boss=boss;
            task.victim=victimPlayer;
            task.row=row;
            task.victimIndex=victimIndex;
            task.botIndex=roles.botIndex;
            task.victimStacks=victimStacks;
            return task;
        }
    }
    return task;
}

void NoteBossTankSwapCast(PlayerbotAI*,Player* bot,BossTankSwapTask const& task)
{
    if (!bot || !task.valid || !task.boss) return;
    TankSwapRecord record;
    record.atMs=NowMs();
    record.fromGuid=task.victim?TortoiseBots::guid::Key(task.victim->GetGUID()):0;
    record.toGuid=TortoiseBots::guid::Key(bot->GetGUID());
    auto const key=TankSwapKey(task.boss->GetInstanceId(),TortoiseBots::guid::Key(task.boss->GetGUID()),task.row->spellId);
    std::lock_guard<std::mutex> lock(g_tankSwapMutex);
    for (auto it=g_tankSwapRecords.begin();it!=g_tankSwapRecords.end();)
        it=record.atMs-it->second.atMs>60000?g_tankSwapRecords.erase(it):std::next(it);
    g_tankSwapRecords[key]=record;
}

bool BossTacticsTankSwapAction::Execute(Event&)
{
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    BossTankSwapTask const task=FindBossTankSwap(ai,bot,fight);
    if (!task.valid) return false;
    char const* taunt=TauntSpellFor(ai,task.boss);
    bool const cast=taunt && ai->CastSpell(std::string(taunt),task.boss);
    if (cast) NoteBossTankSwapCast(ai,bot,task);
    Attack(bot,task.boss);
    return cast;
}

bool BossTacticsTankSwapHoldAction::Execute(Event&)
{
    Unit* boss=TankSwapStandDownBoss(ai,bot,ScanBossTactics(ai,bot));
    if (!boss) return false;
    if (CurrentTarget(ai)==boss) DropTarget(ai,bot);
    bot->AttackStop();
    return true;
}

bool BossTacticsTankSwapTrigger::IsActive()
{
    return FindBossTankSwap(ai,bot,ScanBossTactics(ai,bot)).valid;
}

bool BossTacticsTankSwapHoldTrigger::IsActive()
{
    return TankSwapStandDownBoss(ai,bot,ScanBossTactics(ai,bot))!=nullptr;
}

namespace
{
struct TauntAfterEpisode { uint32 sinceMs=0; uint32 deadlineMs=0; };
using TauntAfterKey=std::tuple<uint32,uint32,uint64,uint32>;
std::mutex g_tauntAfterMutex;
std::map<TauntAfterKey,TauntAfterEpisode> g_tauntAfter;
}

BossTauntAfter FindBossTauntAfter(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    BossTauntAfter task;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunAuraTactics || !bot->IsAlive()) return task;
    RaidTankRoles const roles=GetRaidTankRoles(ai);
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::TauntAfterCast || row->mode!=TacticMode::UntilTank) continue;
        int const owner=int(row->priority);
        if (owner<0 || std::size_t(owner)>=roles.tanks.size()) continue;
        if (roles.tanks[owner]!=bot) continue;
        int const tankIndex=roles.botIndex;
        if (tankIndex!=owner) continue;
        for (Unit* subject:fight.units)
        {
            if (subject->GetEntry()!=TacticSubjectEntry(*row) || !subject->IsAlive()) continue;
            if (TargetTauntImmune(subject)) continue;
            Unit* victim=subject->GetVictim();
            Player* victimPlayer=victim?victim->GetCharmerOrOwnerPlayerOrPlayerItself():nullptr;
            bool const onTank=victimPlayer && PlayerbotAI::IsTank(victimPlayer);
            auto const key=TauntAfterKey(subject->GetInstanceId(),subject->GetEntry(),
                TortoiseBots::guid::Key(subject->GetGUID()),row->spellId);
            uint32 const now=NowMs();
            std::lock_guard<std::mutex> lock(g_tauntAfterMutex);
            auto& episode=g_tauntAfter[key];
            if (onTank) { episode=TauntAfterEpisode();continue; }
            uint32 const deadline=row->param>0.0f?uint32(row->param*1000.0f):10000u;
            if (episode.sinceMs==0 || now-episode.sinceMs>=episode.deadlineMs)
            {
                episode.sinceMs=now;
                episode.deadlineMs=deadline;
            }
            if (now-episode.sinceMs>=episode.deadlineMs) continue;
            task.valid=true;
            task.subject=subject;
            task.row=row;
            task.tankIndex=tankIndex;
            task.deadlineMs=episode.deadlineMs;
            task.sinceMs=now-episode.sinceMs;
            return task;
        }
    }
    return task;
}

void NoteBossTauntAfterCast(PlayerbotAI*,Player*,BossTauntAfter const&) {}

bool BossTacticsTauntAfterAction::Execute(Event&)
{
    BossTauntAfter const task=FindBossTauntAfter(ai,bot,ScanBossTactics(ai,bot));
    if (!task.valid) return false;
    char const* taunt=TauntSpellFor(ai,task.subject);
    bool const cast=taunt && ai->CastSpell(std::string(taunt),task.subject);
    if (cast) NoteBossTauntAfterCast(ai,bot,task);
    Attack(bot,task.subject);
    return cast;
}

bool BossTacticsTauntAfterTrigger::IsActive()
{
    return FindBossTauntAfter(ai,bot,ScanBossTactics(ai,bot)).valid;
}

namespace
{
struct UseObjectRecord
{
    bool seen=false;
    uint32 firstSeenMs=0;
    UseObjectAttempts attempts;
};
using UseObjectKey=std::tuple<uint32,uint64,uint32>;
std::mutex g_useObjectMutex;
std::map<UseObjectKey,UseObjectRecord> g_useObjectRecords;

UseObjectKey UseObjectKeyOf(Unit* boss,BossTacticRow const& row)
{
    return UseObjectKey(boss->GetInstanceId(),TortoiseBots::guid::Key(boss->GetGUID()),row.spellId?row.spellId:row.targetEntry);
}

bool ObjectReady(GameObject* object)
{
    return object && object->isSpawned() && object->GetGoState()==GO_STATE_READY;
}

bool UseObjectRoleFits(PlayerbotAI* ai,Player* bot,std::uint8_t role)
{
    if (role==0) return IsBattleDpsBot(bot);
    if (role==1) return PlayerbotAI::IsHeal(bot);
    return !PlayerbotAI::IsTank(bot);
}

bool UseObjectEligible(PlayerbotAI* ai,Player* bot,GameObject* object,std::uint8_t role)
{
    return ai && bot && object && bot->IsAlive() && bot->GetMapId()==object->GetMapId() &&
        ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT) && ai->CanMove() &&
        UseObjectRoleFits(ai,bot,role);
}
}

UseObjectTask FindBossUseObject(PlayerbotAI* ai,Player* bot)
{
    UseObjectTask task;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunUseObject) return task;
    BossTacticTable const& table=GetBossTactics();
    if (!table.HasUseObjectMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return task;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    uint32 const now=NowMs();
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::UseObject) continue;
        Unit* boss=nullptr;
        for (Unit* unit:fight.units)
            if (unit->GetEntry()==row->bossEntry && unit->IsAlive() && unit->IsInCombat()) { boss=unit;break; }
        if (!boss) continue;
        GameObject* object=boss->FindNearestGameObject(row->targetEntry,row->param);
        if (!ObjectReady(object)) object=nullptr;
        auto const key=UseObjectKeyOf(boss,*row);
        std::lock_guard<std::mutex> lock(g_useObjectMutex);
        UseObjectRecord& record=g_useObjectRecords[key];
        if (!record.seen) { record.seen=true;record.firstSeenMs=now; }
        bool const bossHasAura=row->spellId!=0 && boss->HasAura(row->spellId);
        bool const rowHasAura=row->spellId!=0;
        uint32 const sinceClick=record.attempts.attempted?now-record.attempts.lastAttemptMs:0;
        uint32 const sinceFirst=now-record.firstSeenMs;
        bool const due=UseObjectDue(rowHasAura,bossHasAura,row->windowSec,record.attempts.attempted,sinceClick,sinceFirst);
        uint32 const msToDue=UseObjectMsToDue(rowHasAura,bossHasAura,row->windowSec,record.attempts.attempted,
            sinceClick,sinceFirst);
        if (msToDue>kUseObjectLeadMs && !due) continue;
        // The clicker claim: the eligible group member nearest the object, the lowest guid on a tie.
        std::vector<UseObjectCandidate> candidates;
        std::vector<Player*> players;
        players.push_back(bot);
        if (Group* group=bot->GetGroup())
            for (Player* member:LiveGroupMembers(group))
                if (member && member!=bot) players.push_back(member);
        for (Player* member:players)
        {
            PlayerbotAI* memberAi=GET_PLAYERBOT_AI(member);
            UseObjectCandidate candidate;
            candidate.guid=TortoiseBots::guid::Key(member->GetGUID());
            candidate.distanceYd=object?member->GetDistance(object):0.0f;
            candidate.eligible=UseObjectEligible(memberAi,member,object,row->priority);
            candidates.push_back(candidate);
        }
        int const pick=PickUseObjectClicker(candidates);
        if (pick<0 || candidates[pick].guid!=TortoiseBots::guid::Key(bot->GetGUID())) continue;
        float const bossToObject=object?boss->GetDistance(object):-1.0f;
        task.valid=true;
        task.boss=boss;
        task.object=object;
        task.row=row;
        task.due=due;
        task.msToDue=msToDue;
        task.bossMoving=!boss->movespline->Finalized();
        task.bossToObject=bossToObject;
        task.sinceMs=record.attempts.attempted?sinceClick:sinceFirst;
        task.attemptReady=object && record.attempts.Ready(TortoiseBots::guid::Key(object->GetGUID()),now);
        return task;
    }
    return task;
}

void NoteBossUseObjectClaimLogged(Unit*,BossTacticRow const*) {}

bool BossTacticsUseObjectAction::isPossible()
{
    return MovementAction::isPossible() && ai->CanMove();
}

bool BossTacticsUseObjectAction::Execute(Event&)
{
    UseObjectTask const task=FindBossUseObject(ai,bot);
    if (!task.valid || !task.object) return false;
    if (!bot->GetGameObjectIfCanInteractWith(task.object->GetGUID()))
    {
        if (lastX==task.object->GetPositionX() && lastY==task.object->GetPositionY()) return false;
        lastX=task.object->GetPositionX();
        lastY=task.object->GetPositionY();
        hasLast=true;
        return MoveNear(task.object,4.0f);
    }
    if (!UseObjectClickReady(task.due,task.bossToObject,task.row->param,task.bossMoving,task.attemptReady))
        return false;
    uint32 const now=NowMs();
    {
        auto const key=UseObjectKeyOf(task.boss,*task.row);
        std::lock_guard<std::mutex> lock(g_useObjectMutex);
        if (!g_useObjectRecords[key].attempts.Take(TortoiseBots::guid::Key(task.object->GetGUID()),
                TortoiseBots::guid::Key(bot->GetGUID()),TortoiseBots::guid::Key(bot->GetGUID()),now)) return false;
    }
    return tbhost::UseGameObject(bot,task.object);
}

bool BossTacticsUseObjectTrigger::IsActive()
{
    UseObjectTask const task=FindBossUseObject(ai,bot);
    return task.valid && task.object && (task.due || task.msToDue<=kUseObjectLeadMs);
}

UseObjectAnchor FindBossUseObjectAnchor(PlayerbotAI* ai,Player* bot)
{
    UseObjectAnchor anchor;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunUseObject) return anchor;
    if (!GetBossTactics().HasUseObjectMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return anchor;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    uint32 const now=NowMs();
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::UseObject || row->mode!=TacticMode::TankAnchor) continue;
        Unit* boss=nullptr;
        for (Unit* unit:fight.units)
            if (unit->GetEntry()==row->bossEntry && unit->IsAlive() && unit->IsInCombat()) { boss=unit;break; }
        if (!boss || boss->GetVictim()!=bot) continue;
        GameObject* object=boss->FindNearestGameObject(row->targetEntry,row->param);
        if (!ObjectReady(object)) continue;
        auto const key=UseObjectKeyOf(boss,*row);
        std::lock_guard<std::mutex> lock(g_useObjectMutex);
        UseObjectRecord& record=g_useObjectRecords[key];
        if (!record.seen) { record.seen=true;record.firstSeenMs=now; }
        bool const bossHasAura=row->spellId!=0 && boss->HasAura(row->spellId);
        uint32 const sinceClick=record.attempts.attempted?now-record.attempts.lastAttemptMs:0;
        uint32 const sinceFirst=now-record.firstSeenMs;
        uint32 const msToDue=UseObjectMsToDue(row->spellId!=0,bossHasAura,row->windowSec,
            record.attempts.attempted,sinceClick,sinceFirst);
        float const bossToObject=boss->GetDistance(object);
        if (!TankAnchorWanted(true,msToDue,bossToObject,row->param)) continue;
        float x=0.0f,y=0.0f;
        TankAnchorPoint(object->GetPositionX(),object->GetPositionY(),bot->GetPositionX(),bot->GetPositionY(),
            row->param*0.4f,x,y);
        float const yd=bot->GetDistance2d(x,y);
        if (yd<=3.0f) continue;
        anchor.valid=true;
        anchor.boss=boss;
        anchor.object=object;
        anchor.row=row;
        anchor.bossToObject=bossToObject;
        anchor.tankDistance=yd;
        anchor.x=x;
        anchor.y=y;
        return anchor;
    }
    return anchor;
}

bool BossTacticsObjectAnchorAction::isPossible()
{
    return MovementAction::isPossible() && ai->CanMove();
}

bool BossTacticsObjectAnchorAction::Execute(Event&)
{
    UseObjectAnchor const anchor=FindBossUseObjectAnchor(ai,bot);
    if (!anchor.valid) return false;
    float x=anchor.x,y=anchor.y,z=bot->GetPositionZ();
    if (!ClampMoveToBossAnchor(ai,bot,x,y,z)) return false;
    CheckedMove move(ai);
    return move.Run(x,y,z);
}

bool BossTacticsObjectAnchorTrigger::IsActive()
{
    return FindBossUseObjectAnchor(ai,bot).valid;
}

// claimOnly: the gather claim (BossMover::Gather) holds from the order until the buff lands or the source is gone,
// standing in place included, so the distance tests that end the walk do not end the claim.
SeekTask FindBossSeekRead(PlayerbotAI* ai,Player* bot,bool claimOnly)
{
    SeekTask task;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunSeekAura || !bot->IsAlive()) return task;
    if (!GetBossTactics().HasSeekAuraMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return task;
    if (PlayerbotAI::IsTank(bot)) return task;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::SeekAura) continue;
        if (bot->HasAura(row->spellId)) continue;
        Unit* boss=nullptr;
        for (Unit* unit:fight.units)
            if (unit->GetEntry()==row->bossEntry && unit->IsAlive()) { boss=unit;break; }
        if (!boss) continue;
        if (boss->GetVictim()==bot) continue;
        Unit* source=nullptr;
        for (Unit* unit:fight.units)
            if (unit->GetEntry()==row->targetEntry && unit->IsAlive()) { source=unit;break; }
        if (source)
        {
            float const dist=bot->GetDistance2d(source);
            if (!claimOnly && dist<=row->param) continue;
            task.valid=true;
            task.phase=SeekTask::Phase::Gather;
            task.row=row;
            task.boss=boss;
            task.source=source;
            task.x=source->GetPositionX();
            task.y=source->GetPositionY();
            task.z=source->GetPositionZ();
            task.dist=dist;
            return task;
        }
        DynamicObject* cloud=BossSeekCloud(ai,bot,row->spellId,std::max(60.0f,row->param));
        if (!cloud || !cloud->IsInWorld()) continue;
        float const dist=bot->GetDistance2d(cloud);
        float const radius=std::max(1.0f,cloud->GetRadius());
        if (!claimOnly && dist<=radius) continue;
        task.valid=true;
        task.phase=SeekTask::Phase::Cloud;
        task.row=row;
        task.boss=boss;
        task.cloud=cloud;
        task.x=cloud->GetPositionX();
        task.y=cloud->GetPositionY();
        task.z=cloud->GetPositionZ();
        task.dist=dist;
        return task;
    }
    return task;
}

SeekTask FindBossSeek(PlayerbotAI* ai,Player* bot)
{
    return FindBossSeekRead(ai,bot,false);
}

bool BossSeeking(PlayerbotAI* ai,Player* bot)
{
    return FindBossSeek(ai,bot).valid;
}

bool IsSoughtCloudFor(PlayerbotAI* ai,Player* bot,DynamicObject* dyn)
{
    if (!ai || !bot || !dyn || !sPlayerbotAIConfig.dungeonRunSeekAura) return false;
    if (!GetBossTactics().HasSeekAuraMap(bot->GetMapId())) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::SeekAura && row->spellId==dyn->GetSpellId()) return true;
    return false;
}

bool IsSeekSourceForTankPickup(PlayerbotAI* ai,Player* bot,Unit* unit)
{
    if (!ai || !bot || !unit || !PlayerbotAI::IsTank(bot)) return false;
    if (!GetBossTactics().HasSeekAuraMap(bot->GetMapId())) return false;
    std::unordered_set<std::uint32_t> const& targets=GetBossTactics().SeekTargets(bot->GetMapId());
    return targets.find(unit->GetEntry())!=targets.end();
}

bool BossTacticsSeekAction::isUseful()
{
    return !MoverYields(ai,bot,BossMover::Gather) && FindBossSeek(ai,bot).valid;
}

bool BossTacticsSeekAction::isPossible()
{
    return MovementAction::isPossible() && ai->CanMove();
}

bool BossTacticsSeekAction::Execute(Event&)
{
    if (MoverYields(ai,bot,BossMover::Gather)) return false;
    SeekTask const task=FindBossSeek(ai,bot);
    if (!task.valid) return false;
    // The suppression records only a launched walk: a rejected CheckedMove (active spline, mid-cast) records
    // nothing, so the next tick retries instead of parking the bot off its spore on a coordinate that never moved.
    if (hasLast && lastX==task.x && lastY==task.y && !bot->movespline->Finalized()) return true;
    float x=task.x,y=task.y,z=task.z;
    if (!ClampMoveToBossAnchor(ai,bot,x,y,z)) return false;
    CheckedMove move(ai);
    if (!move.Run(x,y,z)) return false;
    lastX=x;
    lastY=y;
    hasLast=true;
    return true;
}

bool BossTacticsSeekTrigger::IsActive()
{
    return !MoverYields(ai,bot,BossMover::Gather) && FindBossSeek(ai,bot).valid;
}

float BossSpreadYd(PlayerbotAI* ai,Player* bot,float fallback)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunBossSpread) return fallback;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    std::vector<float> params;
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::Spread) params.push_back(row->param);
    return WidestSpreadYd(params,fallback);
}

// The live spread rows' join set: healers join when one of them says `with_healers` (BossSpreadJoins).
static bool BossSpreadHealersJoin(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunBossSpread) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::Spread && row->mode==TacticMode::WithHealers) return true;
    return false;
}

// Whether this bot is in the live spread rows' join set.
static bool BossSpreadJoinsBot(PlayerbotAI* ai,Player* bot)
{
    return BossSpreadJoins(ai->IsRanged(bot),PlayerbotAI::IsHeal(bot),BossSpreadHealersJoin(ai,bot),PlayerbotAI::IsTank(bot));
}

bool BossSpreadLive(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunBossSpread) return false;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    for (BossTacticRow const* row:fight.rows)
        if (row->kind==BossTacticKind::Spread) return true;
    return false;
}

namespace
{
Player* NearestGroupMember(PlayerbotAI* ai,Player* bot,float& ydOut)
{
    Player* best=nullptr;
    float bestYd=0.0f;
    Group* group=bot?bot->GetGroup():nullptr;
    if (!group) { ydOut=0.0f;return nullptr; }
    // Mover eligibility is separate from proximity: with_healers rows (Naxx) avoid every living party member,
    // including melee/tanks that never move to spread. Default AQ rows retain their ranged-only neighbor set
    // so a healer on its own seat does not pull ranged bots off their spacing.
    bool const healersJoin=BossSpreadHealersJoin(ai,bot);
    for (Player* member:LiveGroupMembers(group))
    {
        if (!member || member==bot || !member->IsAlive() || member->GetMapId()!=bot->GetMapId() ||
            (!healersJoin && !BossSpreadJoins(ai->IsRanged(member),PlayerbotAI::IsHeal(member),false,PlayerbotAI::IsTank(member)))) continue;
        float const yd=bot->GetDistance2d(member);
        if (!best || yd<bestYd) { best=member;bestYd=yd; }
    }
    ydOut=bestYd;
    return best;
}
}

bool BossTacticsSpreadSlotAction::isUseful()
{
    if (!BossSpreadLive(ai,bot) || MoverYields(ai,bot,BossMover::Spread)) return false;
    float yd=0.0f;
    Player* member=NearestGroupMember(ai,bot,yd);
    return BossSpreadSlotApplies(BossSpreadJoinsBot(ai,bot),BossSeeking(ai,bot),
        member && !SpreadSlotClear(yd,BossSpreadYd(ai,bot,0.0f)));
}

bool BossTacticsSpreadSlotAction::isPossible()
{
    return MovementAction::isPossible() && ai->CanMove();
}

bool BossTacticsSpreadSlotAction::Execute(Event&)
{
    if (!BossSpreadLive(ai,bot) || MoverYields(ai,bot,BossMover::Spread)) return false;
    float yd=0.0f;
    Player* member=NearestGroupMember(ai,bot,yd);
    if (!member) return false;
    float const spread=BossSpreadYd(ai,bot,0.0f);
    if (SpreadSlotClear(yd,spread)) return false;
    float dx=bot->GetPositionX()-member->GetPositionX();
    float dy=bot->GetPositionY()-member->GetPositionY();
    float const len=std::sqrt(dx*dx+dy*dy);
    if (len<0.01f) { dx=1.0f;dy=0.0f; }
    else { dx/=len;dy/=len; }
    float const centre=SpreadDestinationCentre(spread,bot->GetCombatReach(),member->GetCombatReach(),2.0f);
    float x=member->GetPositionX()+dx*centre;
    float y=member->GetPositionY()+dy*centre;
    float z=bot->GetPositionZ();
    if (!ClampMoveToBossAnchor(ai,bot,x,y,z)) return false;
    CheckedMove move(ai);
    return move.Run(x,y,z);
}

bool BossTacticsSpreadSlotTrigger::IsActive()
{
    if (!BossSpreadLive(ai,bot) || MoverYields(ai,bot,BossMover::Spread)) return false;
    float yd=0.0f;
    Player* member=NearestGroupMember(ai,bot,yd);
    return BossSpreadSlotApplies(BossSpreadJoinsBot(ai,bot),BossSeeking(ai,bot),
        member && !SpreadSlotClear(yd,BossSpreadYd(ai,bot,0.0f)));
}

namespace
{
struct TankPostRecord : TankPostLifetime
{
    ObjectGuid latchedGuid;
    std::uint8_t healers=0;
};
std::mutex g_tankPostMutex;
std::map<std::uint64_t,TankPostRecord> g_tankPosts;

TankPostRecord TankPostRecordOf(Player* bot)
{
    if (!bot) return TankPostRecord();
    std::lock_guard<std::mutex> lock(g_tankPostMutex);
    auto const it=g_tankPosts.find(TortoiseBots::guid::Key(bot->GetGUID()));
    return it==g_tankPosts.end()?TankPostRecord():it->second;
}
}

static BossTankPost FindBossTankPostRead(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight);
// The post task once per bot per tick: the owner's claim, the trigger and the action share one grid search.
BossTankPost FindBossTankPost(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    if (!ai || !bot || !ScanScopeOpen()) return FindBossTankPostRead(ai,bot,fight);
    static thread_local TickMemo<BossTankPost> memo;
    return memo.Get(ai,bot,scanScopeEpoch,[&]{ return FindBossTankPostRead(ai,bot,fight); });
}

static BossTankPost FindBossTankPostRead(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    BossTankPost task;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunTankPost || !bot->IsAlive() ||
        !PlayerbotAI::IsTank(bot)) return task;
    if (!GetBossTactics().HasTankPostMap(bot->GetMapId()) ||
        !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT)) return task;
    RaidTankRoles const roles=GetRaidTankRoles(ai);
    if (roles.botIndex<0) return task;
    uint32 const now=NowMs();
    for (BossTacticRow const* row:fight.rows)
    {
        if (row->kind!=BossTacticKind::TankPost) continue;
        int const slot=int(row->priority);
        bool const mainSlot=slot==0;
        Unit* boss=nullptr;
        for (Unit* unit:fight.units)
            if (unit->GetEntry()==row->bossEntry && unit->IsAlive()) { boss=unit;break; }
        // After a tank swap the slot's tank may hold the boss: it keeps him and the post goes to the other tank
        // (TankPostHolderIndex). The tank that hands the post over drops its record at once, so the reservation, the
        // latch and the post healers follow the new holder instead of waiting out kTankPostLiveMs.
        int bossHolder=-1;
        if (Unit* victim=boss?boss->GetVictim():nullptr)
            for (size_t i=0;i<roles.tanks.size();++i)
                if (roles.tanks[i]==victim) { bossHolder=int(i);break; }
        int const postTank=TankPostHolderIndex(slot,bossHolder);
        if (roles.botIndex!=postTank)
        {
            std::lock_guard<std::mutex> lock(g_tankPostMutex);
            auto const it=g_tankPosts.find(TortoiseBots::guid::Key(bot->GetGUID()));
            if (it!=g_tankPosts.end() &&
                TankPostHandoffDropsRecord(slot,roles.botIndex,postTank,it->second.bossEntry==row->bossEntry))
                g_tankPosts.erase(it);
            continue;
        }
        if (!boss && !mainSlot) continue;
        // Reset identity before selecting a latch, so an old encounter cannot supply a subject.
        TankPostRecord record;
        {
            std::lock_guard<std::mutex> lock(g_tankPostMutex);
            TankPostRecord& entry=g_tankPosts[TortoiseBots::guid::Key(bot->GetGUID())];
            if (BeginTankPostRead(entry,now,kTankPostLiveMs,bot->GetMapId(),row->bossEntry,
                row->targetEntry,boss?TortoiseBots::guid::Key(boss->GetGUID()):0))
                entry.latchedGuid=ObjectGuid();
            entry.healers=row->healers;
            record=entry;
        }
        auto Shackled=[](Unit* unit) {
            Creature* creature=unit?unit->ToCreature():nullptr;
            return creature && (creature->HasAura(9484) || creature->HasAura(9485) || creature->HasAura(10955));
        };
        Unit* subject=record.latched?ai->GetUnit(record.latchedGuid):nullptr;
        bool const latchAlive=subject && subject->IsAlive() && subject->GetMapId()==bot->GetMapId() &&
            subject->GetEntry()==row->targetEntry && !Shackled(subject);
        if (!latchAlive) subject=nullptr;
        auto spotDistance=[&](Unit* unit) {
            return std::hypot(unit->GetPositionX()-row->spotX,unit->GetPositionY()-row->spotY);
        };
        float bestYd=subject?spotDistance(subject):0.0f;
        // A living latched Spawn wins over a closer new Spawn: fight, reservation and healer focus agree.
        if (!subject)
        {
            std::list<Creature*> creatures;
            Trinity::AllCreaturesOfEntryInRange check(bot,row->targetEntry,kTankPostSearchYd);
            Trinity::CreatureListSearcher<Trinity::AllCreaturesOfEntryInRange> searcher(bot,creatures,check);
            Cell::VisitGridObjects(bot,searcher,kTankPostSearchYd);
            for (Creature* c:creatures)
            {
                if (!c || !c->IsAlive() || Shackled(c)) continue;
                float const yd=spotDistance(c);
                if (!subject || yd<bestYd) { subject=c;bestYd=yd; }
            }
        }
        float const botToSpot=spotDistance(bot);
        {
            std::lock_guard<std::mutex> lock(g_tankPostMutex);
            TankPostRecord& entry=g_tankPosts[TortoiseBots::guid::Key(bot->GetGUID())];
            bool const arrived=subject && TankPostArrived(true,true,subject->isTargetableForAttack(),bestYd,row->param);
            UpdateTankPostWave(entry,now,uint32(row->windowSec*1000.0f),latchAlive,
                subject?TortoiseBots::guid::Key(subject->GetGUID()):0,arrived);
            entry.latchedGuid=entry.latched && subject?subject->GetGUID():ObjectGuid();
            record=entry;
        }
        if (record.done) continue;
        // Arrival is latched: a Spawn dragged out of the initial radius is still this post's subject.
        bool const arrived=subject && (record.latched!=0 ||
            TankPostArrived(true,true,subject->isTargetableForAttack(),bestYd,row->param));
        task.valid=true;
        task.boss=boss;
        task.subject=subject;
        task.row=row;
        task.tankIndex=roles.botIndex;
        task.x=row->spotX;
        task.y=row->spotY;
        task.z=row->spotZ;
        task.arrived=arrived;
        // hold_spot: the arrived subject rides the tank away from the spot, so the post drags it back (Drag) while
        // it stays on the tank. The canonical TankPostStep inputs apply: seated yields elsewhere, the band and window
        // still end the post, and a plain row engages where its subject stands.
        bool const holdSpot=row->mode==TacticMode::HoldSpot && sPlayerbotAIConfig.dungeonRunTankPostHoldSpot;
        bool const subjectOnTank=subject && subject->GetVictim()==bot;
        if (!arrived)
            task.step=(botToSpot>2.0f?TankPostDecision::Walk:TankPostDecision::Hold);
        else if (holdSpot && subjectOnTank && botToSpot>kTankPostDragYd)
            task.step=TankPostDecision::Drag;
        else
            task.step=TankPostDecision::Engage;
        return task;
    }
    return task;
}

std::uint64_t TankPostLatchedUnit(Player* bot)
{
    if (!bot || !sPlayerbotAIConfig.dungeonRunTankPostKeepsUnit) return 0;
    TankPostRecord const record=TankPostRecordOf(bot);
    if (record.done || !record.latched) return 0;
    if (NowMs()-record.readMs>kTankPostLiveMs) return 0;
    return record.latched;
}

bool TankPostReservesSubject(PlayerbotAI* ai,Player* bot,Unit* target)
{
    if (!ai || !bot || !target || !sPlayerbotAIConfig.dungeonRunTankPostOwnsSubject) return false;
    Group* group=bot->GetGroup();
    if (!group) return false;
    uint32 const now=NowMs();
    for (Player* member:LiveGroupMembers(group))
    {
        if (!member || member==bot || !member->IsAlive() || member->GetMapId()!=bot->GetMapId()) continue;
        if (!PlayerbotAI::IsTank(member)) continue;
        TankPostRecord const record=TankPostRecordOf(member);
        if (record.done || !record.latched || record.latched!=TortoiseBots::guid::Key(target->GetGUID())) continue;
        if (now-record.readMs>kTankPostLiveMs) continue;
        if (member->GetDistance(target)>kTankPostReserveRangeYd) continue;
        return true;
    }
    return false;
}

TankPostHealDuty FindTankPostHealDuty(PlayerbotAI* ai,Player* bot)
{
    TankPostHealDuty duty;
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunTankPostHealers || !PlayerbotAI::IsHeal(bot)) return duty;
    Group* group=bot->GetGroup();
    if (!group) return duty;
    uint32 const now=NowMs();
    // The post's healers are its first `healers` by guid in the group.
    std::vector<Player*> healers;
    for (Player* member:LiveGroupMembers(group))
        if (member && member->IsAlive() && PlayerbotAI::IsHeal(member)) healers.push_back(member);
    std::sort(healers.begin(),healers.end(),[](Player* a,Player* b)
        { return TortoiseBots::guid::Key(a->GetGUID())<TortoiseBots::guid::Key(b->GetGUID()); });
    for (Player* holder:LiveGroupMembers(group))
    {
        if (!holder || !holder->IsAlive() || !PlayerbotAI::IsTank(holder)) continue;
        TankPostRecord const record=TankPostRecordOf(holder);
        if (record.done || record.healers==0 || now-record.readMs>kTankPostLiveMs) continue;
        std::size_t index=0;
        for (;index<healers.size() && index<record.healers;++index)
            if (healers[index]==bot) break;
        if (index>=record.healers || healers.empty() || healers[index]!=bot) continue;
        duty.holder=holder;
        if (record.latched) duty.unit=ai->GetUnit(record.latchedGuid);
        return duty;
    }
    return duty;
}

// The claims of BossMovementOwnerPolicy.h, read from the movers' own finders, once per bot per AI tick. Each claim is
// the mover's state, not its "needs to walk" test (see the policy header).
namespace
{
thread_local TickMemo<BossMover> ownerMemo;

bool OwnershipOn()
{
    return BossMovementOwnershipOn(sPlayerbotAIConfig.dungeonRunTankPost,sPlayerbotAIConfig.dungeonRunTankPostHealers,
        sPlayerbotAIConfig.dungeonRunSeekAura,sPlayerbotAIConfig.dungeonRunBossSpread,
        sPlayerbotAIConfig.dungeonRunAuraTactics);
}

// Whether `unit` is a live kill_first subject of this fight (any row's priority): the target a re-rank left behind
// still counts until the kill-first action switches it (#727 review after #674's distance/healer re-rank).
bool KillFirstListed(BossTacticsFight const& fight,Unit* unit)
{
    if (!unit || !unit->IsAlive() || unit->HasBreakableByDamageCrowdControlAura()) return false;
    for (auto* row:fight.rows)
        if (row->kind==BossTacticKind::KillFirst && TacticSubjectEntry(*row)==unit->GetEntry()) return true;
    return false;
}

bool KillPickOutOfSeatReach(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight,BossStandTarget const& seat)
{
    if (!seat.valid) return false;
    Unit* target=CurrentTarget(ai);
    Unit* pick=FindBossKillFirst(ai,bot,fight);
    // The reach refuses a walk while the bot or its target stands in a hostile ground ring (ReachTargetAction::isUseful);
    // a claim it cannot act on would only hold the bot off its seat, so it rests until the ring is gone.
    std::vector<AoeHazardCircle> rings;
    CollectDamagingDynObjHazards(ai,bot,rings,true);
    auto refused=[&](Unit* unit){
        for (AoeHazardCircle const& ring:rings)
            if (InsideAoeHazard(ring,bot->GetPositionX(),bot->GetPositionY(),bot->GetPositionZ()) ||
                InsideAoeHazard(ring,unit->GetPositionX(),unit->GetPositionY(),unit->GetPositionZ()))
                return true;
        return false;
    };
    float const reach=ai->IsRanged(bot)?ai->GetRange("spell"):bot->GetCombatReach()+5.0f;
    auto seatTo=[&](Unit* unit){
        return std::max(0.0f,std::hypot(seat.x-unit->GetPositionX(),seat.y-unit->GetPositionY())-unit->GetCombatReach());
    };
    // The kill-first target being walked to (the pick, or the one a re-rank just left behind), and the pending pick:
    // either out of reach from the seat keeps the claim, so the handoff between them never hands the bot to the seat.
    bool const targetListed=target && KillFirstListed(fight,target) && !refused(target);
    bool const pickPending=pick && pick!=target && !refused(pick);
    return KillPickReachClaims(seat.valid,targetListed,targetListed?seatTo(target):0.0f,reach) ||
        KillPickReachClaims(seat.valid,pickPending,pickPending?seatTo(pick):0.0f,reach);
}

// The flee trigger's own refusals, without its distance test (a carrier that ran clear keeps the claim).
bool FleeRowClaims(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)
{
    BossTacticRow const* row=ActiveFleeRow(ai,bot,fight);
    bool const toTank=row && row->mode==TacticMode::ToTank;
    bool tankUsable=false;
    if (toTank)
    {
        Player* tank=GetRaidTankRoles(ai).MainTank();
        tankUsable=tank && tank!=bot && tank->IsAlive() && tank->GetMapId()==bot->GetMapId();
    }
    return FleeClaims(row!=nullptr,toTank,PlayerbotAI::IsTank(bot),tankUsable);
}

BossMoverClaims ReadBossMoverClaims(PlayerbotAI* ai,Player* bot)
{
    BossMoverClaims c;
    BossTacticsFight const fight=ScanBossTactics(ai,bot);
    c.survival=FreezeAuraOnBot(ai,bot,fight)!=0 || FleeRowClaims(ai,bot,fight) ||
        EscapeClaims(FindBossCastDanger(ai,bot,fight).caster!=nullptr,
            ai->GetAiObjectContext()->GetValue<time_t>("manual time",kAvoidCastFailedPark)->Get()>time(nullptr)) ||
        EscapeClaims(FindBossFrontDanger(ai,bot,fight)!=nullptr,
            ai->GetAiObjectContext()->GetValue<time_t>("manual time",kFrontStepFailedPark)->Get()>time(nullptr));
    if (c.survival) return c;
    c.tankPost=FindBossTankPost(ai,bot,fight).valid;
    if (c.tankPost) return c;
    c.dutyHealer=FindTankPostHealDuty(ai,bot).holder!=nullptr;
    if (c.dutyHealer) return c;
    c.gather=FindBossSeekRead(ai,bot,true).valid;
    if (c.gather) return c;
    BossStandTarget const seat=FindBossStand(ai,bot);
    c.killPickReach=KillPickOutOfSeatReach(ai,bot,fight,seat);
    c.stand=seat.valid;
    if (c.killPickReach || c.stand) return c;
    // The spread walker's own eligibility (the row's join set, not seeking), so the claim never holds a bot the walker
    // refuses.
    if (BossSpreadLive(ai,bot))
    {
        float yd=0.0f;
        Player* member=NearestGroupMember(ai,bot,yd);
        c.spread=BossSpreadSlotApplies(BossSpreadJoinsBot(ai,bot),BossSeeking(ai,bot),
            member && !SpreadSlotClear(yd,BossSpreadYd(ai,bot,0.0f)));
    }
    return c;
}
}

BossMover BossMovementOwnerOf(PlayerbotAI* ai,Player* bot)
{
    if (!ai || !bot || !OwnershipOn() || !Ready(ai,bot)) return BossMover::None;
    if (!ScanScopeOpen()) return BossMovementOwner(ReadBossMoverClaims(ai,bot));
    return ownerMemo.Get(ai,bot,scanScopeEpoch,[&]{ return BossMovementOwner(ReadBossMoverClaims(ai,bot)); });
}

bool BossMovementOwnedByTactics(PlayerbotAI* ai,Player* bot)
{
    return BossMovementOwnerOf(ai,bot)!=BossMover::None;
}

bool BossOwnerHoldsCasterReach(PlayerbotAI* ai,Player* bot,Unit* target)
{
    if (!ai || !bot || !OwnershipOn()) return false;
    BossMover const owner=BossMovementOwnerOf(ai,bot);
    if (owner==BossMover::None) return false;
    bool targetIsKillPick=false;
    if (owner==BossMover::KillPickReach && target)
    {
        // The walk may go to the pending pick or to the kill-first target a re-rank left behind, nowhere else.
        BossTacticsFight const fight=ScanBossTactics(ai,bot);
        targetIsKillPick=FindBossKillFirst(ai,bot,fight)==target || KillFirstListed(fight,target);
    }
    return CasterReachHeld(owner,targetIsKillPick);
}

bool BossOwnerHoldsMeleeReach(PlayerbotAI* ai,Player* bot,Unit* target)
{
    if (!ai || !bot || !OwnershipOn()) return false;
    BossMover const owner=BossMovementOwnerOf(ai,bot);
    if (owner==BossMover::None) return false;
    bool targetIsKillPick=false;
    if (owner==BossMover::KillPickReach && target)
    {
        BossTacticsFight const fight=ScanBossTactics(ai,bot);
        targetIsKillPick=FindBossKillFirst(ai,bot,fight)==target || KillFirstListed(fight,target);
    }
    return MeleeReachHeld(owner,targetIsKillPick);
}

bool BossOwnerHoldsHealReach(PlayerbotAI* ai,Player* bot,Unit* target)
{
    if (!ai || !bot || !OwnershipOn()) return false;
    BossMover const owner=BossMovementOwnerOf(ai,bot);
    if (owner==BossMover::None) return false;
    bool targetIsDutyFocus=false;
    if (owner==BossMover::DutyHealer && target)
    {
        TankPostHealDuty const duty=FindTankPostHealDuty(ai,bot);
        targetIsDutyFocus=target==duty.holder || (duty.unit && target==duty.unit);
    }
    return HealReachHeld(owner,targetIsDutyFocus);
}

bool BossHealerHeldOnPost(PlayerbotAI* ai,Player* bot)
{
    return ai && bot && FindTankPostHealDuty(ai,bot).holder!=nullptr;
}

bool BossSeatVetoesReach(PlayerbotAI* ai,Player* bot)
{
    bool const seatValid=FindBossStand(ai,bot).valid;
    if (!seatValid || !OwnershipOn()) return seatValid;
    return SeatVetoesReach(seatValid,BossMovementOwnerOf(ai,bot));
}

bool BossTacticsTankPostAction::Execute(Event&)
{
    if (MoverYields(ai,bot,BossMover::TankPost)) return false;
    BossTankPost const task=FindBossTankPost(ai,bot,ScanBossTactics(ai,bot));
    if (!task.valid) return false;
    // The last-point guard is rearmed by failure: a rejected launch (active spline, mid-cast, clamped-out point)
    // records nothing, so the next tick retries instead of suppressing itself forever on a coordinate that never
    // moved. A live spline to the same point is left alone.
    auto WalkGuarded=[&](float x,float y,float z,Unit* face)
    {
        if (hasLast && lastX==x && lastY==y && !bot->movespline->Finalized()) return true;
        float cx=x,cy=y,cz=z;
        if (!ClampMoveToBossAnchor(ai,bot,cx,cy,cz)) return false;
        CheckedMove move(ai);
        if (!move.Run(cx,cy,cz,face)) return false;
        lastX=x;lastY=y;
        hasLast=true;
        return true;
    };
    if (TankPostHoldSettled(task.step,std::sqrt(bot->GetExactDist2dSq(task.x,task.y)))) return false;
    if (task.step==TankPostDecision::Walk || task.step==TankPostDecision::Hold ||
        task.step==TankPostDecision::Leash)
        return WalkGuarded(task.x,task.y,task.z,nullptr);
    if (!task.subject || !task.subject->IsAlive()) return false;
    // Revalidate crowd control at use time: the selection skips shackled Guardians, but a shackle can land between
    // the scan and this tick. Attacking a shackled Guardian breaks it; a shackled latch releases on the next read.
    if (Creature* sc=task.subject->ToCreature())
        if (sc->HasAura(9484) || sc->HasAura(9485) || sc->HasAura(10955)) return false;
    // The intercept only works if the tank actually closes: Attack() with no maxDistance reports success while
    // standing 65 yd off, consuming the ACTION_EMERGENCY+2 turn every tick. Walk the Engage step into melee reach
    // first (the taunt then lands from range), and walk the Drag step back to the spot after the pickup.
    if (task.step==TankPostDecision::Drag)
        return WalkGuarded(task.x,task.y,task.z,task.subject);
    if (!bot->IsWithinMeleeRange(task.subject))
    {
        float const reach=bot->GetCombatReach()+task.subject->GetCombatReach()+4.0f/3.0f;
        float dx=bot->GetPositionX()-task.subject->GetPositionX();
        float dy=bot->GetPositionY()-task.subject->GetPositionY();
        float const len=std::hypot(dx,dy);
        if (len<=0.1f) return false;
        float x=task.subject->GetPositionX()+dx/len*reach*0.8f;
        float y=task.subject->GetPositionY()+dy/len*reach*0.8f;
        if (!WalkGuarded(x,y,task.subject->GetPositionZ(),task.subject)) return false;
        // Still walking there: the attack below would consume the turn while 65 yd off.
        if (!bot->IsWithinMeleeRange(task.subject)) return true;
    }
    Unit* const victim=task.subject->GetVictim();
    if (sPlayerbotAIConfig.dungeonRunTankPostTaunts && TankPostMayTaunt(int(task.row->priority),
        victim && PlayerbotAI::IsTank(victim->GetCharmerOrOwnerPlayerOrPlayerItself()),
        victim && task.boss && task.boss->GetVictim()==victim))
    {
        char const* taunt=TauntSpellFor(ai,task.subject);
        if (taunt && ai->CastSpell(std::string(taunt),task.subject)) return true;
    }
    // Settled: in reach, nothing to take back. Reissuing Attack() on the current victim reports success and ends
    // the engine turn at ACTION_EMERGENCY+2, starving the tank's own threat rotation. Yield so the lower-priority
    // actions run; the post trigger stays live and re-fires if the subject moves off, dies or retargets.
    if (bot->GetVictim()==task.subject) return false;
    return Attack(bot,task.subject);
}

bool BossTacticsTankPostHealerAction::Execute(Event&)
{
    if (MoverYields(ai,bot,BossMover::DutyHealer)) return false;
    TankPostHealDuty const duty=FindTankPostHealDuty(ai,bot);
    if (!duty.holder) return false;
    Unit* focus=duty.unit?duty.unit:duty.holder;
    if (bot->GetDistance2d(focus)<=kTankPostHealerYd) return false;
    // The suppression records only a launched walk: a rejected MoveNear (LOS, mid-cast, active spline) records
    // nothing, so the next tick retries instead of parking the healer out of range on a coordinate that never moved.
    if (hasLast && lastX==focus->GetPositionX() && lastY==focus->GetPositionY() && !bot->movespline->Finalized())
        return true;
    if (!MoveNear(focus,kTankPostHealerYd)) return false;
    lastX=focus->GetPositionX();
    lastY=focus->GetPositionY();
    hasLast=true;
    return true;
}

bool BossTacticsTankPostHealerTrigger::IsActive()
{
    if (MoverYields(ai,bot,BossMover::DutyHealer)) return false;
    TankPostHealDuty const duty=FindTankPostHealDuty(ai,bot);
    if (!duty.holder) return false;
    Unit* focus=duty.unit?duty.unit:duty.holder;
    return TankPostHealerFar(bot->GetDistance2d(focus));
}

bool BossTacticsTankPostTrigger::IsActive()
{
    return !MoverYields(ai,bot,BossMover::TankPost) && FindBossTankPost(ai,bot,ScanBossTactics(ai,bot)).valid;
}

bool AreaTauntRefusedByPost(PlayerbotAI* ai,Player* bot,const char*)
{
    if (!ai || !bot || !sPlayerbotAIConfig.dungeonRunTankPostOwnsSubject) return false;
    Group* group=bot->GetGroup();
    if (!group) return false;
    std::set<ObjectGuid> seen;
    std::list<Unit*> members;
    members.push_back(bot);
    for (Player* player:LiveGroupMembers(group))
        if (player) members.push_back(player);
    for (Unit* member:members)
    {
        if (!member || !member->IsInWorld()) continue;
        for (Unit* attacker:member->getAttackers())
        {
            if (!attacker || !attacker->IsAlive() || attacker->IsPlayer()) continue;
            if (!seen.insert(attacker->GetGUID()).second) continue;
            if (bot->GetDistance2d(attacker)>kAreaTauntRadiusYd) continue;
            if (TankPostReservesSubject(ai,bot,attacker)) return true;
        }
    }
    return false;
}

bool BossTacticsEnterTrigger::IsActive() { return Wanted(bot) && !ai->HasStrategy("boss tactics",BotState::BOT_STATE_COMBAT); }
bool BossTacticsLeaveTrigger::IsActive() { return bot->IsInWorld() && !bot->IsBeingTeleported() && !Wanted(bot); }
bool BossTacticsInterruptTrigger::IsActive() { return FindBossInterrupt(ai,bot,ScanBossTactics(ai,bot)).caster!=nullptr; }
bool BossTacticsKillFirstTrigger::IsActive()
{
    Unit* pick=FindBossKillFirst(ai,bot,ScanBossTactics(ai,bot));
    return pick && (bot->GetVictim()!=pick || ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get()!=pick);
}
bool BossTacticsFrontTrigger::IsActive() { return FindBossFrontDanger(ai,bot,ScanBossTactics(ai,bot))!=nullptr; }
bool BossTacticsAvoidCastTrigger::IsActive() { return FindBossCastDanger(ai,bot,ScanBossTactics(ai,bot)).caster!=nullptr; }
bool BossTacticsStandTrigger::IsActive()
{
    if (MoverYields(ai,bot,BossMover::Stand)) return false;
    auto seat=FindBossStand(ai,bot);
    return seat.valid && !StandArrived(bot->GetPositionX(),bot->GetPositionY(),seat.x,seat.y) && bot->movespline->Finalized();
}
float BossTacticsFreezeMultiplier::GetValue(Action* action)
{
    if (!action || !sPlayerbotAIConfig.dungeonRunAuraTactics) return 1.0f;
    // The breath watchdog is not the bot's own movement: a frozen bot under water still comes up.
    if (action->getName() == "surface for breath") return 1.0f;
    if (!GetBossTactics().HasAuraTacticMap(bot->GetMapId())) return 1.0f;
    uint32 const aura=FreezeAuraOnBot(ai,bot,ScanBossTactics(ai,bot));
    if (!aura) return 1.0f;
    return FreezeHoldsAction(true,dynamic_cast<BossTacticsFreezeAction*>(action)!=nullptr)?1.0f:0.0f;
}

float BossTacticsSeekHoldMultiplier::GetValue(Action* action)
{
    if (!action || !sPlayerbotAIConfig.dungeonRunSeekAura) return 1.0f;
    // The breath watchdog owns the bot's movement while it surfaces: a hold never keeps it under water.
    if (action->getName() == "surface for breath") return 1.0f;
    // With the owner rule on, the hold follows the owner (BossMovementOwnerPolicy.h): a gathering bot is held in place
    // at the source too, and a survival owner's step behind is never held.
    if (OwnershipOn())
    {
        bool const seek=dynamic_cast<BossTacticsSeekAction*>(action)!=nullptr;
        bool const survival=dynamic_cast<BossTacticsFleeAction*>(action) || dynamic_cast<BossTacticsAvoidCastAction*>(action) ||
            dynamic_cast<BossTacticsFreezeAction*>(action) || dynamic_cast<BossTacticsStepBehindAction*>(action) ||
            dynamic_cast<AvoidAoeAction*>(action) || dynamic_cast<FleeFromAreaAction*>(action);
        bool const targetPick=dynamic_cast<AttackAction*>(action)!=nullptr;
        return BossMoverHoldsAction(BossMovementOwnerOf(ai,bot),dynamic_cast<MovementAction*>(action)!=nullptr,seek,
            survival,targetPick)?0.0f:1.0f;
    }
    if (dynamic_cast<BossTacticsSeekAction*>(action) || dynamic_cast<BossTacticsFleeAction*>(action) ||
        dynamic_cast<BossTacticsAvoidCastAction*>(action) || dynamic_cast<BossTacticsFreezeAction*>(action))
        return 1.0f;
    if (!dynamic_cast<MovementAction*>(action)) return 1.0f;
    return BossSeeking(ai,bot)?0.0f:1.0f;
}

bool ItemReadyTrigger::IsActive()
{
    return itemID!=0 && ai && ai->HasItemInInventory(itemID);
}

bool BossRowProtectionPotionReadyTrigger::IsActive()
{
    if (!sPlayerbotAIConfig.dungeonRunBossProtectionPotion) return false;
    Player* bot=ai->GetBot();
    ProtectionPotion const potion=BossRowProtectionPotion(ai,bot);
    if (!potion.itemId || !ai->HasItemInInventory(potion.itemId)) return false;
    return BossRowPotionDue(potion,bot->HasAura(potion.buffSpellId),uint8(bot->GetHealthPct()),
        uint8(sPlayerbotAIConfig.lowHealth),bot->GetLevel());
}

void BossTacticsStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    // An interrupt goes first: a listed cast that lands costs more than a target switch.
    triggers.push_back(new TriggerNode("boss tactics interrupt",
        NextAction::array(0,new NextAction("boss tactics interrupt",ACTION_INTERRUPT+1),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics dispel sweep",
        NextAction::array(0,new NextAction("boss tactics dispel sweep",ACTION_HIGH+4),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics kill first",
        NextAction::array(0,new NextAction("boss tactics kill first",ACTION_HIGH+1),nullptr)));
    // A cursed healer or off-tank strikes its own Shade just below a critical heal.
    triggers.push_back(new TriggerNode("boss tactics carrier strike",
        NextAction::array(0,new NextAction("boss tactics carrier strike",ACTION_CRITICAL_HEAL-1),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics hold kill",
        NextAction::array(0,new NextAction("boss tactics hold kill",ACTION_HIGH+2),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics linked death",
        NextAction::array(0,new NextAction("boss tactics linked death",ACTION_HIGH+3),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics dps hold",
        NextAction::array(0,new NextAction("boss tactics dps hold",ACTION_HIGH+4),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics freeze",
        NextAction::array(0,new NextAction("boss tactics freeze",ACTION_EMERGENCY+7),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics flee",
        NextAction::array(0,new NextAction("boss tactics flee",ACTION_EMERGENCY+6),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics use object",
        NextAction::array(0,new NextAction("boss tactics use object",ACTION_INTERRUPT+2),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics object anchor",
        NextAction::array(0,new NextAction("boss tactics object anchor",ACTION_HIGH+5),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics tank swap",
        NextAction::array(0,new NextAction("boss tactics tank swap",ACTION_EMERGENCY+4),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics tank swap hold",
        NextAction::array(0,new NextAction("boss tactics tank swap hold",ACTION_HIGH+5),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics taunt after",
        NextAction::array(0,new NextAction("boss tactics taunt after",ACTION_HIGH+7),nullptr)));
    triggers.push_back(new TriggerNode("boss tank post",
        NextAction::array(0,new NextAction("boss tactics tank post",ACTION_EMERGENCY+2),nullptr)));
    triggers.push_back(new TriggerNode("boss tank post healer",
        NextAction::array(0,new NextAction("boss tactics tank post healer",ACTION_HIGH+8),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics burn mana",
        NextAction::array(0,new NextAction("boss tactics burn mana",ACTION_HIGH+3),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics ranged only",
        NextAction::array(0,new NextAction("boss tactics ranged only",ACTION_HIGH+2),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics avoid cast",
        NextAction::array(0,new NextAction("boss tactics avoid cast",ACTION_EMERGENCY+6),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics seek",
        NextAction::array(0,new NextAction("boss tactics seek",ACTION_EMERGENCY+5),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics stand",
        NextAction::array(0,new NextAction("boss tactics stand",ACTION_EMERGENCY),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics spread slot",
        NextAction::array(0,new NextAction("boss tactics spread slot",ACTION_EMERGENCY+1),nullptr)));
    triggers.push_back(new TriggerNode("boss row protection potion ready",
        NextAction::array(0,new NextAction("boss protection potion",ACTION_HIGH),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics front",
        NextAction::array(0,new NextAction("boss tactics step behind",ACTION_HIGH),nullptr)));
    triggers.push_back(new TriggerNode("leave boss tactics",
        NextAction::array(0,new NextAction("disable boss tactics strategy",100.0f),nullptr)));
}

void BossTacticsStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("boss tactics freeze",
        NextAction::array(0,new NextAction("boss tactics freeze",ACTION_EMERGENCY+7),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics avoid cast",
        NextAction::array(0,new NextAction("boss tactics avoid cast",ACTION_EMERGENCY+6),nullptr)));
    triggers.push_back(new TriggerNode("leave boss tactics",
        NextAction::array(0,new NextAction("disable boss tactics strategy",100.0f),nullptr)));
}

void BossTacticsStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("boss tactics freeze",
        NextAction::array(0,new NextAction("boss tactics freeze",ACTION_EMERGENCY+7),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics flee",
        NextAction::array(0,new NextAction("boss tactics flee",ACTION_EMERGENCY+6),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics tank swap",
        NextAction::array(0,new NextAction("boss tactics tank swap",ACTION_EMERGENCY+4),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics tank swap hold",
        NextAction::array(0,new NextAction("boss tactics tank swap hold",ACTION_HIGH+5),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics avoid cast",
        NextAction::array(0,new NextAction("boss tactics avoid cast",ACTION_EMERGENCY+6),nullptr)));
    triggers.push_back(new TriggerNode("boss tactics seek",
        NextAction::array(0,new NextAction("boss tactics seek",ACTION_EMERGENCY+5),nullptr)));
}
namespace
{
// Once on the kill-first creature, the generic assist and AoE re-picks would swing the bot back to the boss the next
// tick; the same holds the raid's other focused picks.
class TargetHoldMultiplier : public Multiplier
{
public:
    explicit TargetHoldMultiplier(PlayerbotAI* ai):Multiplier(ai,"boss target hold") { }
    float GetValue(Action* action) override
    {
        if (!action || dynamic_cast<CastHealingSpellAction*>(action)) return 1;
        Player* bot=ai->GetBot();
        BossTacticsFight const fight=ScanBossTactics(ai,bot);
        // A tank the swap moved off still builds threat on the boss: every action aimed at it stands down until the
        // stand-down ends (the hold action drops the pick itself).
        if (Unit* off=StandDownBossCached(ai,bot,fight))
            if (action->GetTarget()==off && action->getName()!="boss tactics tank swap hold") return 0;
        Unit* pick=FindBossKillFirst(ai,bot,fight);
        if (!pick) return 1;
        std::string name=action->getName();
        if (name=="boss tactics kill first" || name=="boss tactics interrupt" || FiveManSafetyAction(name)) return 1;
        if (dynamic_cast<AttackAction*>(action) && name!="melee") return 0;
        Unit* target=action->GetTarget();
        if (target && target!=pick && Engaged(bot,target) && action->getThreatType()!=ActionThreatType::ACTION_THREAT_NONE) return 0;
        return 1;
    }
};
}
void BossTacticsStrategy::InitCombatMultipliers(std::list<Multiplier*>& multipliers)
{
    multipliers.push_back(new TargetHoldMultiplier(ai));
    multipliers.push_back(new BossTacticsFreezeMultiplier(ai));
    multipliers.push_back(new BossTacticsSeekHoldMultiplier(ai));
}
void BossTacticsStrategy::InitNonCombatMultipliers(std::list<Multiplier*>& multipliers)
{
    multipliers.push_back(new BossTacticsFreezeMultiplier(ai));
}
void BossTacticsStrategy::InitReactionMultipliers(std::list<Multiplier*>& multipliers)
{
    multipliers.push_back(new BossTacticsFreezeMultiplier(ai));
    multipliers.push_back(new BossTacticsSeekHoldMultiplier(ai));
}
void DungeonStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    // The breath watchdog is in both engines: an idle party, a follower and a fighting bot all run the dungeon
    // strategy, so whichever engine is ticking surfaces a bot whose breath runs low; it owns the movement while it does.
    triggers.push_back(new TriggerNode("breath low",
        NextAction::array(0, new NextAction("surface for breath", ACTION_EMERGENCY + 5), nullptr)));
    triggers.push_back(new TriggerNode("charmed ally shoot",
        NextAction::array(0, new NextAction("shoot", ACTION_NORMAL + 5), nullptr)));
    triggers.push_back(new TriggerNode("charmed ally auto shot",
        NextAction::array(0, new NextAction("auto shot", ACTION_NORMAL + 5), nullptr)));
    triggers.push_back(new TriggerNode("charmed ally melee",
        NextAction::array(0, new NextAction("melee", ACTION_NORMAL + 5), nullptr)));
    triggers.push_back(new TriggerNode("enter boss tactics",NextAction::array(0,new NextAction("enable boss tactics strategy",100),nullptr)));
    // A bot summoned straight into a raid goes to combat without a non-combat tick, so the map switch lives here too.
    triggers.push_back(new TriggerNode("enter raid dungeon",NextAction::array(0,new NextAction("enable raid dungeon strategy",100),nullptr)));
}
void DungeonStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    InitCombatTriggers(triggers);
    triggers.push_back(new TriggerNode("leave raid dungeon",NextAction::array(0,new NextAction("disable raid dungeon strategy",100),nullptr)));
}
void DungeonStrategy::InitCombatMultipliers(std::list<Multiplier*>& multipliers)
{
    multipliers.push_back(new CharmedAllyHoldMultiplier(ai));
}

bool BreathWatchTrigger::IsActive()
{
    LastMovement& lastMove = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    // A surfacing already under way stays owned until the action ends it (breath full or the minute spent): the trigger must keep
    // feeding it even on a tick where the timer has not started yet.
    if (lastMove.breathSurfaceSinceMs)
        return true;
    if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || !bot->IsAlive() || bot->GetTransport() || bot->IsInFlight() ||
        bot->IsFlying())
    {
        lastMove.breathUnderwaterSinceMs = 0;
        lastMove.breathRetrySinceMs = 0;
        return false;
    }
    if (!bot->IsUnderWater())
    {
        lastMove.breathUnderwaterSinceMs = 0;
        lastMove.breathRetrySinceMs = 0;
        return false;
    }
    float level = 0.0f, groundZ = 0.0f;
    bool const deep = ai::DeepWaterUnder(bot, level, groundZ);
    uint32 const nowMs = WorldTimer::getMSTime();
    // The live run's question -- is the watch evaluated for a run member at all? -- answers itself here: one bot event row per
    // bot per 30 s whenever the trigger reaches it under water, whatever the breath and whether the water is deep enough for the
    // surfacing rule. No row in a run's bot_events.csv means the trigger did not run, not that the bot had air. The row also
    // carries the liquid read (surface, floor, lava/slime) and the fatigue timer, so a bot that dies with no Due row can be
    // told apart: a wrong depth read, a dark-water fatigue death, or a trigger that did not run.
    if (ai::BotSwimPolicy::BreathSeenDue(true, nowMs, lastMove.breathSeenLogMs))
    {
        lastMove.breathSeenLogMs = nowMs ? nowMs : 1;
        float seenLevel = 0.0f, seenFloor = 0.0f;
        bool seenHazard = false;
        bool const read = ai::BotLiquidRead(bot, seenLevel, seenFloor, seenHazard);
        char liquidText[128];
        std::snprintf(liquidText, sizeof(liquidText), " read=%d level=%.1f floor=%.1f z=%.1f hazard=%d fatigue=%dms",
            read ? 1 : 0, seenLevel, seenFloor, bot->GetPositionZ(), seenHazard ? 1 : 0,
            bot->GetMirrorTimerLeft(FATIGUE_TIMER));
        sPlayerbotAIConfig.logEvent(ai, "BreathWatchSeen",
            "breath=" + std::to_string(bot->GetMirrorTimerLeft(BREATH_TIMER)) + "ms",
            std::string(deep ? "deep=1" : "deep=0") + liquidText);
    }
    // No depth gate: the bot is under water by the core's own state (checked above), which is what runs the breath timer. The
    // deep-water probe is only the surface level for the move (the live run read it false for bots at 0 ms of breath).
    int32 const breathLeft = bot->GetMirrorTimerLeft(BREATH_TIMER);
    // Water breathing disables the core timer: the bot cannot drown, so the unknown-timer fallback must not surface it.
    if (breathLeft < 0 && bot->HasAuraType(SPELL_AURA_WATER_BREATHING))
    {
        lastMove.breathUnderwaterSinceMs = 0;
        lastMove.breathRetrySinceMs = 0;
        return false;
    }
    // The action reads the same clock (a disabled breath timer has no other countdown); starting it here means the first surfacing
    // is due after kBreathUnknownMs under water, not one more wait after the trigger first fired.
    if (!lastMove.breathUnderwaterSinceMs)
        lastMove.breathUnderwaterSinceMs = nowMs ? nowMs : 1;
    bool const due = ai::BotSwimPolicy::BreathWatchDue(true, breathLeft, nowMs, lastMove.breathUnderwaterSinceMs,
        lastMove.breathSurfaceSinceMs, lastMove.breathRetrySinceMs);
    if (due)
    {
        // The live round's one question -- was the watch ever needed? -- had no answer while the action's own line was detail-only
        // and nothing here spoke. The count rides a bot event row (one per bot per 30 s), so it is there whether or not the action
        // could start.
        ++lastMove.breathDueCount;
        if (!lastMove.breathDueLogMs || nowMs - lastMove.breathDueLogMs >= 30000)
        {
            lastMove.breathDueLogMs = nowMs ? nowMs : 1;
            sPlayerbotAIConfig.logEvent(ai, "BreathWatchDue", "breath=" + std::to_string(breathLeft) + "ms",
                "due=" + std::to_string(lastMove.breathDueCount));
        }
    }
    return due;
}

void RaidDungeonStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("raid boss fight start",NextAction::array(0,new NextAction("enable raid boss fight strategy",100),nullptr)));
}

void RaidBossFightStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("raid boss fight end",NextAction::array(0,new NextAction("disable raid boss fight strategy",100),nullptr)));
}
void RaidBossFightStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers) { InitNonCombatTriggers(triggers); }

bool RaidDungeonEnterTrigger::IsActive()
{
    RaidStrategyEntry const* entry=RaidStrategyForMap(bot->GetMapId());
    if (!entry) return false;
    return RaidStrategyEnterDue(bot->IsInWorld(),bot->IsBeingTeleported(),
        ai->HasStrategy(entry->strategy,BotState::BOT_STATE_COMBAT),bot->GetMapId(),entry->map);
}
bool RaidDungeonLeaveTrigger::IsActive()
{
    for (size_t i=0;i<kRaidStrategyCount;++i)
    {
        RaidStrategyEntry const& entry=kRaidStrategies[i];
        if (RaidStrategyLeaveDue(bot->IsInWorld(),bot->IsBeingTeleported(),
                ai->HasStrategy(entry.strategy,BotState::BOT_STATE_COMBAT),bot->GetMapId(),entry.map))
            return true;
    }
    return false;
}
bool RaidDungeonEnterStrategyAction::Execute(Event&)
{
    RaidStrategyEntry const* entry=RaidStrategyForMap(bot->GetMapId());
    if (!entry || !bot->IsInWorld() || bot->IsBeingTeleported()) return false;
    if (ai->HasStrategy(entry->strategy,BotState::BOT_STATE_COMBAT)) return false;
    ai->ChangeStrategy(std::string("+")+entry->strategy,BotState::BOT_STATE_ALL);
    return true;
}
bool RaidDungeonLeaveStrategyAction::Execute(Event&)
{
    if (!bot->IsInWorld() || bot->IsBeingTeleported()) return false;
    bool dropped=false;
    for (size_t i=0;i<kRaidStrategyCount;++i)
    {
        RaidStrategyEntry const& entry=kRaidStrategies[i];
        if (entry.map==bot->GetMapId() || !ai->HasStrategy(entry.strategy,BotState::BOT_STATE_COMBAT)) continue;
        ai->ChangeStrategy(std::string("-")+entry.strategy,BotState::BOT_STATE_ALL);
        dropped=true;
    }
    return dropped;
}
bool RaidBossFightStartTrigger::IsActive()
{
    if (!RaidFightWanted(bot) || ai->HasStrategy("raid boss fight",BotState::BOT_STATE_COMBAT)) return false;
    return RaidBossFightEnterDue(true,false,false,EngagedRaidBoss(ai,bot)!=nullptr);
}
bool RaidBossFightEndTrigger::IsActive()
{
    if (!ai->HasStrategy("raid boss fight",BotState::BOT_STATE_COMBAT)) return false;
    return RaidBossFightLeaveDue(bot->IsInWorld(),bot->IsBeingTeleported(),true,EngagedRaidBoss(ai,bot)!=nullptr);
}
bool RaidBossFightEnableStrategyAction::Execute(Event&)
{
    if (ai->HasStrategy("raid boss fight",BotState::BOT_STATE_COMBAT)) return false;
    ai->ChangeStrategy("+raid boss fight",BotState::BOT_STATE_ALL);
    return true;
}
bool RaidBossFightDisableStrategyAction::Execute(Event&)
{
    if (!ai->HasStrategy("raid boss fight",BotState::BOT_STATE_COMBAT)) return false;
    ai->ChangeStrategy("-raid boss fight",BotState::BOT_STATE_ALL);
    return true;
}
}
