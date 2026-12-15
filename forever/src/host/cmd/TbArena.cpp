// `.tb arena`: see TbArena.h. A bot is moved to a free slot on GM Island, one creature (or a small group) is summoned there, and the
// fight is judged from the world tick until it ends; the bot is then put back where it stood. The `[ARENA]` lines are the shared contract
// in forever-local/diag/arena/common.md.
#include "host/TbCoreGlue.h"
#include "host/cmd/TbArena.h"

#include "CharmInfo.h"
#include "Chat.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1


#include "TbBotMgr.h"
#include "host/TbH3.h"
#include "host/TbSpellHelpers.h"
#include "host/cmd/TbArenaPure.h"
#include "host/cmd/TbBenchPure.h"

#include "ai/playerbot/PlayerbotAI.h"
#include "PlayerbotAIStorage.h"

#include "Creature.h"
#include "CreatureAI.h"
#include "CreatureData.h"
#include "GridDefines.h"
#include "Log.h"
#include "Map.h"
#include "MapManager.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "PathGenerator.h"
#include "PhasingHandler.h"
#include "Player.h"
#include "SpellAuraDefines.h"
#include "SpellHistory.h"
#include "TemporarySummon.h"
#include "UpdateFields.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace arena
{
using namespace h3;

namespace
{
constexpr uint32 kIslandMapId = 1;
constexpr float kIslandX = 16226.0f;
constexpr float kIslandY = 16257.0f;
constexpr float kIslandZ = 13.0f;
constexpr float kSlotArriveYd = 5.0f;
constexpr float kSpawnDistanceYd = 20.0f;
constexpr uint32 kSpawnDespawnMs = 150000;
constexpr uint32 kHostileFaction = 14;

struct Slot
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    bool taken = false;
    bool bad = false;   // no direction gave a spawn the bot can walk to: never offered again
};

struct Home
{
    uint32 mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float o = 0.0f;
};

enum class Phase { Travel, Ready, Fight };

struct PendingSpellDmg
{
    ObjectGuid attackerGuid;
    uint32 damage = 0;
    bool valid = false;
};

struct Fight
{
    ObjectGuid botGuid;
    ObjectGuid requesterGuid;
    std::string botName;
    uint32 classId = 0;
    uint32 level = 0;
    uint32 entry = 0;
    std::string mobName;
    uint32 mobLevel = 0;
    uint32 mobArmor = 0;
    int count = 1;
    uint32 levelWanted = 0;
    bool dummy = false;
    bool dummyActive = false;
    bool fightBack = false;
    uint32 durationMs = 0;
    int slot = -1;
    float spawnAngle = 0.0f;
    Phase phase = Phase::Travel;
    uint32 phaseMs = 0;
    uint32 travelMs = 0;
    uint32 fightMs = 0;
    uint32 noContactMs = 0;
    bool pet = false;
    std::string kit;
    Home home;
    std::vector<ObjectGuid> spawns;
    std::map<uint32, uint32> casts;
    bench::BenchTally bench;
    PendingSpellDmg pendingSpellDmg;
};

std::atomic<uint32> g_activeBenches{ 0 };

std::mutex& FightsMutex()
{
    static std::mutex m;
    return m;
}

std::map<uint64, Fight>& Fights()
{
    static std::map<uint64, Fight> fights;
    return fights;
}

bool FindDummyTemplate(uint32& outEntry, CreatureTemplate const*& outTmpl)
{
    outEntry = 0;
    outTmpl = nullptr;
    for (uint32 candidate : bench::kDummyEntryCandidates)
    {
        if (CreatureTemplate const* tmpl = sObjectMgr->GetCreatureTemplate(candidate))
        {
            outEntry = candidate;
            outTmpl = tmpl;
            return true;
        }
    }
    return false;
}

void OrderAttackDummy(Player* bot, Creature* dummy)
{
    if (!bot || !dummy || !dummy->IsAlive())
        return;
    bot->SetSelection(dummy->GetGUID());
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
        return;
    ai->EndStayForOrder();
    ai->DoSpecificAction("attack my target", ai::Event("tb arena", "", bot), true);
    if (ai::AiObjectContext* ctx = ai->GetAiObjectContext())
    {
        ctx->GetValue<ObjectGuid>("explicit attack target")->Set(dummy->GetGUID());
        ctx->GetValue<ObjectGuid>("attack target")->Set(dummy->GetGUID());
        ctx->GetValue<Unit*>("current target")->Set(dummy);
    }
}

void ClearDummyOrder(Player* bot)
{
    if (!bot)
        return;
    if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
    {
        if (ai::AiObjectContext* ctx = ai->GetAiObjectContext())
        {
            ctx->GetValue<ObjectGuid>("explicit attack target")->Set(ObjectGuid());
            ctx->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
            ctx->GetValue<Unit*>("current target")->Set(nullptr);
        }
        bot->CombatStopWithPets(true);
        bot->InterruptNonMeleeSpells(false);
        ai->Reset(false);
    }
}

std::vector<Slot>& Slots()
{
    static std::vector<Slot> slots;
    static bool built = false;
    if (built)
        return slots;
    built = true;

    Map* map = sMapMgr->FindMap(kIslandMapId, 0);
    if (!map)
        map = sMapMgr->PrewarmContinentMap(kIslandMapId);
    if (map)
    {
        PhaseShift const& phase = PhasingHandler::GetEmptyPhaseShift();
        for (Spot const& spot : GridSpots(kIslandX, kIslandY))
        {
            if (!MapManager::IsValidMapCoord(kIslandMapId, spot.x, spot.y))
                continue;
            float const z = map->GetHeight(phase, spot.x, spot.y, kIslandZ + 100.0f, true, 300.0f);
            if (z <= INVALID_HEIGHT || z < kIslandZ - 50.0f || map->IsInWater(phase, spot.x, spot.y, z))
                continue;
            slots.push_back(Slot{ spot.x, spot.y, z, false });
        }
    }
    TC_LOG_INFO("tortoisebots", "[ARENA] slots={} island=gm", uint32(slots.size()));
    return slots;
}

int FreeSlot()
{
    std::vector<Slot>& slots = Slots();
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (!slots[i].taken && !slots[i].bad)
            return int(i);
    return -1;
}

void FreeSlot(int index)
{
    std::vector<Slot>& slots = Slots();
    if (index >= 0 && std::size_t(index) < slots.size())
        slots[std::size_t(index)].taken = false;
}

bool Say(ChatHandler* handler, std::string const& line)
{
    handler->PSendSysMessage("TortoiseBots: arena %s", line.c_str());
    return true;
}

bool Refuse(ChatHandler* handler, std::string const& bot, char const* reason)
{
    return Say(handler, "refused bot=" + bot + " reason=" + reason);
}

// A bot named on the command: in the world, a host bot, with an AI controller.
Player* ResolveBot(std::string const& name)
{
    Player* bot = FindOnline(name);
    if (!bot || !IsHostBot(bot) || !PlayerbotAIStorage::Instance().GetAI(bot))
        return nullptr;
    return bot;
}

bool HasLivingPet(Player* bot)
{
    if (Pet* pet = bot->GetPet(); pet && pet->IsAlive())
        return true;
    // GetGuardianPet() clears the pet slot of a normal pet it does not recognise, so read the minion by guid instead.
    ObjectGuid const guid = bot->GetPetGUID();
    if (guid.IsEmpty())
        return false;
    Creature* minion = ObjectAccessor::GetCreatureOrPetOrVehicle(*bot, guid);
    return minion && minion->IsAlive() && minion->HasUnitTypeMask(UNIT_MASK_GUARDIAN);
}

std::string CombatStrategies(Player* bot)
{
    static std::string const prefix = "combat strategies: ";
    for (std::string const& line : BotMgr::Instance().DescribeBrain(bot->GetGUID()))
        if (line.compare(0, prefix.size(), prefix) == 0)
            return KitText(std::string_view(line).substr(prefix.size()));
    return std::string();
}

// The arena runs fight after fight with about a second between them, but a hunter's
// Revive Pet is a 10 s channel and the class keeps Call Pet off a dead pet on purpose.
// A pet that died in fight N therefore loaded back from its saved corpse is cleared
// here the way EffectResurrectPet does it, so fight N+1 measures the class in combat
// instead of a petless hunter the class had no downtime to fix.
void RestorePet(Player* bot)
{
    Pet* pet = bot->GetPet();
    if (!pet)
    {
        if (PetStable const* stable = bot->GetPetStable())
        {
            // The stable remembers the pet's dead body when it is not out; summoning slot 0 loads it for the revive.
            auto const dead = std::find_if(stable->ActivePets.begin(), stable->ActivePets.end(),
                [](Optional<PetStable::PetInfo> const& info) { return info && !info->Health; });
            if (dead != stable->ActivePets.end())
            {
                bot->SummonPet(0, PetSaveMode(std::distance(stable->ActivePets.begin(), dead)), 0.0f, 0.0f, 0.0f, 0.0f, 0);
                pet = bot->GetPet();
            }
        }
    }
    if (!pet)
        return;
    if (!pet->IsAlive())
    {
        float x, y, z;
        bot->GetClosePoint(x, y, z, pet->GetCombatReach(), PET_FOLLOW_DIST, pet->GetFollowAngle());
        pet->NearTeleportTo(x, y, z, bot->GetOrientation());
        pet->Relocate(x, y, z, bot->GetOrientation());
        pet->ReplaceAllDynamicFlags(UNIT_DYNFLAG_NONE);
        pet->RemoveUnitFlag(UNIT_FLAG_SKINNABLE);
        pet->setDeathState(ALIVE);
        pet->ClearUnitState(UNIT_STATE_ALL_ERASABLE);
        if (CharmInfo* ci = pet->GetCharmInfo())
        {
            ci->SaveStayPosition();
            ci->SetIsAtStay(ci->HasStayCommand());
            ci->SetIsFollowing(false);
            ci->SetIsCommandAttack(false);
            ci->SetIsCommandFollow(false);
            ci->SetIsReturning(false);
        }
    }
    pet->SetHealth(pet->GetMaxHealth());
}

void FillHealthAndPower(Player* bot)
{
    bot->SetHealth(bot->GetMaxHealth());
    for (int power = POWER_MANA; power < MAX_POWERS; ++power)
        bot->SetFullPower(Powers(power));
    bot->GetSpellHistory()->ResetAllCooldowns();
    RestorePet(bot);
}

Creature* SpawnCreature(Player* bot, ObjectGuid guid)
{
    if (bot)
        if (Creature* creature = ObjectAccessor::GetCreature(*bot, guid))
            return creature;
    if (Map* map = sMapMgr->FindMap(kIslandMapId, 0))
        return map->GetCreature(guid);
    return nullptr;
}

void SetSpawnLevel(Creature* creature, uint8 level)
{
    // The plain level is only the fallback for creatures without content tuning: GetLevelForTarget() reads the scaling range,
    // so a `level=` fight must pin both ends of it (and the delta) to the same level.
    auto minLevel = creature->m_values.ModifyValue(&Unit::m_unitData).ModifyValue(&UF::UnitData::ScalingLevelMin);
    UF::SetUpdateFieldValue(minLevel, int32(level));
    auto maxLevel = creature->m_values.ModifyValue(&Unit::m_unitData).ModifyValue(&UF::UnitData::ScalingLevelMax);
    UF::SetUpdateFieldValue(maxLevel, int32(level));
    auto levelDelta = creature->m_values.ModifyValue(&Unit::m_unitData).ModifyValue(&UF::UnitData::ScalingLevelDelta);
    UF::SetUpdateFieldValue(levelDelta, int32(0));
    creature->SetLevel(level);
    creature->UpdateLevelDependantStats();
    creature->SetHealth(creature->GetMaxHealth());
}

// A spawn the bot cannot walk to (across water, up a cliff) never meets it: both stand still until the fight is called broke.
bool WalkableSpawnPoint(Player* bot, float angle, float& x, float& y, float& z)
{
    bot->GetNearPoint(nullptr, x, y, z, kSpawnDistanceYd, angle);
    if (std::fabs(z - bot->GetPositionZ()) > 6.0f)
        return false;
    PathGenerator path(bot);
    path.CalculatePath(x, y, z);
    return (path.GetPathType() & PATHFIND_NORMAL) != 0;
}

// The first of eight directions around the bot where a spawn can walk to it; false when there is none.
bool PickSpawnAngle(Player* bot, Fight& fight)
{
    for (int i = 0; i < 8; ++i)
    {
        float const angle = bot->GetOrientation() + float(i) * float(M_PI) / 4.0f;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (WalkableSpawnPoint(bot, angle, x, y, z))
        {
            fight.spawnAngle = angle;
            return true;
        }
    }
    return false;
}

bool SpawnAndEngage(Player* bot, Fight& fight)
{
    if (!PickSpawnAngle(bot, fight))
    {
        Slots()[std::size_t(fight.slot)].bad = true;
        TC_LOG_INFO("tortoisebots", "[ARENA] slot={} dropped: no walkable spawn point", fight.slot);
        return false;
    }
    uint32 mobLevel = 0;
    for (int i = 0; i < fight.count; ++i)
    {
        // The spawns stand in an arc in front of the bot; the middle one is straight ahead.
        float const spread = fight.count == 1 ? 0.0f
            : (float(i) / float(fight.count - 1) - 0.5f) * float(M_PI) / 2.0f;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        // A spread point on unwalkable ground falls back to the direction already found walkable.
        if (!WalkableSpawnPoint(bot, fight.spawnAngle + spread, x, y, z) && !WalkableSpawnPoint(bot, fight.spawnAngle, x, y, z))
            continue;

        TempSummon* summon = bot->SummonCreature(fight.entry, Position(x, y, z, bot->GetOrientation()),
            TEMPSUMMON_TIMED_OR_DEAD_DESPAWN, Milliseconds(kSpawnDespawnMs));
        if (!summon)
            continue;

        Creature* creature = summon;
        if (fight.levelWanted)
            SetSpawnLevel(creature, uint8(fight.levelWanted));
        if (!mobLevel)
            mobLevel = creature->GetLevelForTarget(bot);
        if (fight.dummy)
        {
            uint32 const targetArmor = bench::BossArmorForLevel(mobLevel);
            // The core's own way (Creature::SelectLevel): the flat base armour, then the stat recalculation writes the field.
            creature->SetStatFlatModifier(UNIT_MOD_ARMOR, BASE_VALUE, float(targetArmor));
            creature->UpdateArmor();
            if (creature->GetMaxHealth() < bench::kDummyMinMaxHealth)
                creature->SetMaxHealth(bench::kDummyMinMaxHealth);
            creature->SetHealth(std::max<uint64>(1, (creature->GetMaxHealth() * 9ull) / 10ull));
            fight.mobArmor = creature->GetArmor();
        }
        if (!creature->IsHostileTo(bot))
            creature->SetFaction(kHostileFaction);
        if (fight.dummy && !fight.fightBack)
        {
            creature->SetReactState(REACT_PASSIVE);
        }
        else
        {
            if (CreatureAI* ai = creature->AI())
                ai->AttackStart(bot);
            if (!creature->GetVictim())
                creature->EngageWithTarget(bot);
        }
        fight.spawns.push_back(creature->GetGUID());
    }
    if (fight.spawns.empty())
        return false;
    fight.mobLevel = mobLevel;
    if (fight.dummy)
    {
        if (!fight.dummyActive)
        {
            fight.dummyActive = true;
            g_activeBenches.fetch_add(1, std::memory_order_relaxed);
        }
        fight.bench.BeginMana(uint32(bot->GetPower(POWER_MANA)));
        if (Creature* dummy = SpawnCreature(bot, fight.spawns.front()))
            OrderAttackDummy(bot, dummy);
        TC_LOG_INFO("tortoisebots", "[BENCH] start bot={} class={} level={} entry={} mob={} moblevel={} armor={} secs={} fightback={}",
            fight.botName, fight.classId, fight.level, fight.entry, fight.mobName, fight.mobLevel, fight.mobArmor,
            fight.durationMs / 1000, fight.fightBack ? 1 : 0);
    }
    else
    {
        TC_LOG_INFO("tortoisebots", "[ARENA] start bot={} class={} level={} entry={} mob={} moblevel={} count={}",
            fight.botName, fight.classId, fight.level, fight.entry, fight.mobName, fight.mobLevel, fight.count);
    }
    return true;
}

// Bots on their way home: the pet comes back once the bot has landed (see the resummon on the island).
std::map<uint64, uint32>& Returning()
{
    static std::map<uint64, uint32> returning;
    return returning;
}

void Finish(Fight& fight, Outcome arenaOutcome, bench::Outcome benchOutcome = bench::Outcome::Done)
{
    Player* bot = ObjectAccessor::FindPlayer(fight.botGuid);
    if (fight.dummyActive)
    {
        fight.dummyActive = false;
        g_activeBenches.fetch_sub(1, std::memory_order_relaxed);
    }
    if (fight.dummy)
    {
        if (bot)
            fight.bench.SampleMana(uint32(bot->GetPower(POWER_MANA)));
        bench::ResultMeta meta;
        meta.botName = fight.botName;
        meta.classId = fight.classId;
        meta.level = fight.level;
        meta.entry = fight.entry;
        meta.mobName = fight.mobName;
        meta.mobLevel = fight.mobLevel;
        meta.armor = fight.mobArmor;
        meta.fightBack = fight.fightBack;
        meta.outcome = benchOutcome;
        meta.secs = fight.fightMs / 1000.0;
        meta.pet = fight.pet;
        meta.kit = fight.kit;
        meta.slot = fight.slot;

        bench::BenchTally tallyCopy;
        {
            std::lock_guard<std::mutex> lock(FightsMutex());
            tallyCopy = fight.bench;
        }
        TC_LOG_INFO("tortoisebots", "{}", bench::FormatResultLine(meta, tallyCopy));
        for (bench::SpellRow const& row : tallyCopy.SortedRows())
            TC_LOG_INFO("tortoisebots", "{}", bench::FormatSpellLine(fight.botName, row, meta.secs, tallyCopy.TotalDamage()));
        if (!fight.requesterGuid.IsEmpty())
            if (Player* gm = ObjectAccessor::FindPlayer(fight.requesterGuid); gm && gm->GetSession())
                ChatHandler(gm->GetSession()).SendSysMessage(bench::FormatChatSummary(meta, tallyCopy));
        ClearDummyOrder(bot);
    }
    else
    {
        uint32 alive = 0, mobhp = 0;
        for (ObjectGuid guid : fight.spawns)
            if (Creature* creature = SpawnCreature(bot, guid); creature && creature->IsAlive())
            {
                ++alive;
                mobhp = std::max(mobhp, HealthPct(uint32(creature->GetHealth()), uint32(creature->GetMaxHealth())));
            }
        uint32 const hp = bot ? HealthPct(uint32(bot->GetHealth()), uint32(bot->GetMaxHealth())) : 0;
        uint32 const killed = uint32(fight.spawns.size()) - alive;
        TC_LOG_INFO("tortoisebots",
            "[ARENA] result bot={} class={} level={} entry={} mob={} moblevel={} count={} outcome={} secs={:.1f} hp={} mobhp={} killed={} pet={} kit={} casts={} slot={}",
            fight.botName, fight.classId, fight.level, fight.entry, fight.mobName, fight.mobLevel, fight.count,
            OutcomeName(arenaOutcome), fight.fightMs / 1000.0, hp, mobhp, killed, fight.pet ? 1 : 0, fight.kit,
            CastsText(fight.casts), fight.slot);
    }

    for (ObjectGuid guid : fight.spawns)
        if (Creature* creature = SpawnCreature(bot, guid); creature && creature->IsAlive())
            creature->DespawnOrUnsummon();

    if (bot)
    {
        if (!bot->IsAlive())
        {
            bot->ResurrectPlayer(1.0f);
            bot->SpawnCorpseBones();
        }
        if (bot->IsAlive())
            bot->SetHealth(bot->GetMaxHealth());
        if (!bot->IsBeingTeleported())
            if (bot->TeleportTo(WorldLocation(fight.home.mapId, fight.home.x, fight.home.y, fight.home.z, fight.home.o),
                TELE_TO_NOT_UNSUMMON_PET))
                Returning()[fight.botGuid.GetCounter()] = 0;
    }
    FreeSlot(fight.slot);
}

void TickFight(Fight& fight, uint32 diff, bool& done)
{
    done = false;
    Player* bot = ObjectAccessor::FindPlayer(fight.botGuid);
    if (!bot)
    {
        Finish(fight, Outcome::Gone, bench::Outcome::Gone);
        done = true;
        return;
    }

    if (!fight.pet && HasLivingPet(bot))
        fight.pet = true;

    if (fight.phase == Phase::Travel)
    {
        fight.travelMs += diff;
        if (fight.travelMs >= kTravelTimeoutMs)
        {
            Finish(fight, Outcome::Gone, bench::Outcome::Gone);
            done = true;
            return;
        }
        if (!bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetMapId() != kIslandMapId)
            return;
        Slot const& slot = Slots()[std::size_t(fight.slot)];
        float const dx = bot->GetPositionX() - slot.x;
        float const dy = bot->GetPositionY() - slot.y;
        float const dz = bot->GetPositionZ() - slot.z;
        if (dx * dx + dy * dy + dz * dz > kSlotArriveYd * kSlotArriveYd)
            return;

        bot->RemoveAurasByType(SPELL_AURA_MOUNTED);
        // A far teleport puts the pet away until the client's world-port answer, which a bot session never sends.
        bot->ResummonPetTemporaryUnSummonedIfAny();
        FillHealthAndPower(bot);
        fight.phase = Phase::Ready;
        fight.phaseMs = 0;
        return;
    }

    if (fight.phase == Phase::Ready)
    {
        fight.phaseMs += diff;
        if (fight.phaseMs < kReadyMs)
            return;
        if (!SpawnAndEngage(bot, fight))
        {
            Finish(fight, Outcome::Gone, bench::Outcome::Gone);
            done = true;
            return;
        }
        fight.phase = Phase::Fight;
        fight.fightMs = 0;
        fight.noContactMs = 0;
        return;
    }

    fight.fightMs += diff;
    if (fight.dummy)
    {
        fight.bench.SampleMana(uint32(bot->GetPower(POWER_MANA)));
        int alive = 0;
        Creature* dummy = nullptr;
        for (ObjectGuid guid : fight.spawns)
            if (Creature* creature = SpawnCreature(bot, guid); creature && creature->IsAlive())
            {
                ++alive;
                dummy = creature;
                if (!fight.fightBack && creature->GetVictim())
                    creature->AttackStop();
            }
        if (dummy && bot->IsAlive())
        {
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
                if (ai::AiObjectContext* ctx = ai->GetAiObjectContext())
                    if (ctx->GetValue<ObjectGuid>("explicit attack target")->Get() != dummy->GetGUID())
                        OrderAttackDummy(bot, dummy);
        }
        bench::Outcome const bOutcome = bench::JudgeBench(!bot->IsAlive(), alive, fight.fightMs, fight.durationMs);
        if (bOutcome != bench::Outcome::Running)
        {
            Finish(fight, Outcome::Timeout, bOutcome);
            done = true;
        }
        return;
    }

    int alive = 0;
    bool contact = false;
    Unit* const victim = bot->GetVictim();
    // A guardian's slot reads through the guid: GetGuardianPet() clears a normal pet's slot it does not recognise.
    Unit* pet = bot->GetPet();
    if (!pet)
        if (ObjectGuid const guid = bot->GetPetGUID(); !guid.IsEmpty())
            if (Creature* minion = ObjectAccessor::GetCreatureOrPetOrVehicle(*bot, guid))
                if (minion->HasUnitTypeMask(UNIT_MASK_GUARDIAN))
                    pet = minion;
    bool const petAlive = pet && pet->IsAlive();
    Unit* const petVictim = petAlive ? pet->GetVictim() : nullptr;
    for (ObjectGuid guid : fight.spawns)
    {
        Creature* creature = SpawnCreature(bot, guid);
        if (!creature || !creature->IsAlive())
            continue;
        ++alive;
        ContactState state;
        state.botVictimIsSpawn = victim == creature;
        state.spawnVictimIsBot = creature->GetVictim() == bot;
        state.petAlive = petAlive;
        state.petVictimIsSpawn = petVictim == creature;
        state.spawnVictimIsPet = petAlive && creature->GetVictim() == pet;
        if (IsFightContact(state))
            contact = true;
    }
    if (contact)
        fight.noContactMs = 0;
    else
        fight.noContactMs += diff;

    Outcome const outcome = Judge(!bot->IsAlive(), alive, fight.fightMs, fight.noContactMs);
    if (outcome != Outcome::Running)
    {
        Finish(fight, outcome);
        done = true;
    }
}
} // namespace

bool HandleArena(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    Args const parsed = ParseArgs(args.w);
    if (!parsed.ok || (!parsed.dummy && parsed.level > MAX_LEVEL))
        return Say(handler, "usage: .tb arena <bot> <creature entry> [count 1-5] [level=<n>] | .tb arena <bot> dummy [seconds=60] [level=63] [fightback=0|1]");

    Player* bot = ResolveBot(parsed.bot);
    if (!bot)
        return Refuse(handler, parsed.bot, "unknown-bot");

    uint32 entry = parsed.entry;
    CreatureTemplate const* tmpl = nullptr;
    if (parsed.dummy)
        FindDummyTemplate(entry, tmpl);
    else
        tmpl = sObjectMgr->GetCreatureTemplate(entry);

    if (!tmpl)
        return Refuse(handler, bot->GetName(), "no-creature");
    if (!bot->IsAlive())
        return Refuse(handler, bot->GetName(), "dead");
    if (bot->IsInCombat())
        return Refuse(handler, bot->GetName(), "in-combat");

    Map* map = bot->FindMap();
    if (!map || map->IsDungeon() || map->IsBattlegroundOrArena() || bot->InBattleground())
        return Refuse(handler, bot->GetName(), "instance");

    uint64 const key = bot->GetGUID().GetCounter();
    {
        std::lock_guard<std::mutex> lock(FightsMutex());
        if (Fights().count(key))
            return Refuse(handler, bot->GetName(), "busy");
    }
    if (bot->IsBeingTeleported() || bot->IsInFlight())
        return Refuse(handler, bot->GetName(), "busy");

    int const slot = FreeSlot();
    if (slot < 0)
        return Refuse(handler, bot->GetName(), "no-slot");
    Slot& spot = Slots()[std::size_t(slot)];

    Fight fight;
    fight.botGuid = bot->GetGUID();
    if (handler && handler->GetSession() && handler->GetSession()->GetPlayer())
        fight.requesterGuid = handler->GetSession()->GetPlayer()->GetGUID();
    fight.botName = bot->GetName();
    fight.classId = bot->GetClass();
    fight.level = bot->GetLevel();
    fight.entry = entry;
    fight.mobName = NameWithUnderscores(tmpl->Name);
    fight.count = parsed.count;
    fight.levelWanted = parsed.level;
    fight.dummy = parsed.dummy;
    fight.fightBack = parsed.fightBack;
    fight.durationMs = parsed.seconds * 1000u;
    fight.slot = slot;
    fight.kit = CombatStrategies(bot);
    fight.pet = HasLivingPet(bot);
    fight.home = Home{ bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetOrientation() };

    if (!bot->TeleportTo(WorldLocation(kIslandMapId, spot.x, spot.y, spot.z, bot->GetOrientation()), TELE_TO_NOT_UNSUMMON_PET))
        return Refuse(handler, bot->GetName(), "busy");
    spot.taken = true;
    {
        std::lock_guard<std::mutex> lock(FightsMutex());
        Fights().emplace(key, std::move(fight));
    }
    if (parsed.dummy)
        return Say(handler, "started bot=" + bot->GetName() + " mode=dummy seconds=" + std::to_string(parsed.seconds) +
            " level=" + std::to_string(parsed.level) + " slot=" + std::to_string(slot));
    return Say(handler, "started bot=" + bot->GetName() + " slot=" + std::to_string(slot));
}

void Update(uint32 diff)
{
    for (auto it = Returning().begin(); it != Returning().end();)
    {
        it->second += diff;
        Player* bot = ObjectAccessor::FindConnectedPlayer(ObjectGuid::Create<HighGuid::Player>(it->first));
        bool const landed = bot && bot->IsInWorld() && !bot->IsBeingTeleported();
        if (landed)
            bot->ResummonPetTemporaryUnSummonedIfAny();
        if (landed || !bot || it->second >= kTravelTimeoutMs)
            it = Returning().erase(it);
        else
            ++it;
    }
    for (auto it = Fights().begin(); it != Fights().end();)
    {
        bool done = false;
        TickFight(it->second, diff, done);
        if (done)
        {
            std::lock_guard<std::mutex> lock(FightsMutex());
            it = Fights().erase(it);
        }
        else
            ++it;
    }
}

void OnSpellCast(Player* player, SpellInfo const* spellInfo)
{
    if (!player || !spellInfo)
        return;
    std::lock_guard<std::mutex> lock(FightsMutex());
    auto const it = Fights().find(player->GetGUID().GetCounter());
    if (it == Fights().end() || it->second.phase != Phase::Fight)
        return;
    if (it->second.dummy)
        it->second.bench.RecordCast(spellInfo->Id, TbSpellHelpers::SpellName(spellInfo), false);
    else
        ++it->second.casts[spellInfo->Id];
}

namespace
{
Fight* FindDummyFightLocked(ObjectGuid victimGuid)
{
    for (auto& kv : Fights())
    {
        Fight& f = kv.second;
        if (!f.dummy || f.phase != Phase::Fight)
            continue;
        for (ObjectGuid g : f.spawns)
            if (g == victimGuid)
                return &f;
    }
    return nullptr;
}
} // namespace

void OnDamageSpell(Unit* attacker, Unit* victim, uint32 damage, SpellInfo const* spellInfo)
{
    if (g_activeBenches.load(std::memory_order_relaxed) == 0 || !victim || !attacker)
        return;
    std::lock_guard<std::mutex> lock(FightsMutex());
    Fight* f = FindDummyFightLocked(victim->GetGUID());
    if (!f)
        return;
    Player* owner = attacker->GetCharmerOrOwnerPlayerOrPlayerItself();
    if (!owner || owner->GetGUID() != f->botGuid)
        return;
    bool const isPet = attacker != owner;
    uint32 const spellId = spellInfo ? spellInfo->Id : 0;
    char const* name = spellInfo ? TbSpellHelpers::SpellName(spellInfo) : (isPet ? "pet_melee" : "melee");
    f->bench.RecordDamage(spellId, name, damage, isPet, false);
    f->pendingSpellDmg = PendingSpellDmg{ attacker->GetGUID(), damage, true };
}

void OnDamage(Unit* attacker, Unit* victim, uint32& damage)
{
    if (g_activeBenches.load(std::memory_order_relaxed) == 0 || !victim)
        return;
    bool isBenchDummy = false;
    {
        std::lock_guard<std::mutex> lock(FightsMutex());
        Fight* f = FindDummyFightLocked(victim->GetGUID());
        if (!f)
            return;
        isBenchDummy = true;
        if (attacker)
        {
            bool const consumedSpell = f->pendingSpellDmg.valid &&
                f->pendingSpellDmg.attackerGuid == attacker->GetGUID() &&
                f->pendingSpellDmg.damage == damage;
            if (consumedSpell)
            {
                f->pendingSpellDmg.valid = false;
            }
            else
            {
                Player* owner = attacker->GetCharmerOrOwnerPlayerOrPlayerItself();
                if (owner && owner->GetGUID() == f->botGuid)
                {
                    bool const isPet = attacker != owner;
                    f->bench.RecordDamage(0, isPet ? "pet_melee" : "melee", damage, isPet, false);
                }
            }
        }
    }
    if (isBenchDummy)
    {
        bench::UnkillableHitResult const guard = bench::ResolveUnkillableHit(
            uint64(victim->GetHealth()), uint64(victim->GetMaxHealth()), damage);
        if (guard.setHealth)
            victim->SetHealth(guard.newHealth);
        damage = guard.clampedDamage;
    }
}
} // namespace arena
} // namespace TortoiseBots

#else

#include "host/TbH3.h"

namespace TortoiseBots
{
namespace arena
{
bool HandleArena(ChatHandler* handler, Trinity::ChatCommands::Tail args)
{
    return h3::NotBuilt(handler, args, "arena");
}

void Update(uint32 /*diff*/) { }

void OnSpellCast(Player* /*player*/, SpellInfo const* /*spellInfo*/) { }

void OnDamageSpell(Unit* /*attacker*/, Unit* /*victim*/, uint32 /*damage*/, SpellInfo const* /*spellInfo*/) { }

void OnDamage(Unit* /*attacker*/, Unit* /*victim*/, uint32& /*damage*/) { }
} // namespace arena
} // namespace TortoiseBots

#endif
