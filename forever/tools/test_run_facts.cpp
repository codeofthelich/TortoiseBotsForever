// Standalone check of package F6 (the run leader's facts glue, forever/src/host/run/TbRunFactsPure.h): no game types, no server.
//   cd <worktree> && python3 forever/tools/facts_rfc_rows.py ragefire_chasm /tmp/rfc_rows.tsv
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_run_facts.cpp -o /tmp/test_run_facts
//   /tmp/test_run_facts /tmp/rfc_rows.tsv forever/docs/RUN-S6-F-FIELDS.tsv [--table]
//
// It runs the REAL Turtle decision header (DungeonRun::Tick) over the exported Ragefire Chasm plan (9 legs, 84 steps) with a SCRIPTED world that implements
// the StepWorld interface and fills the plain observation structs the way the ForeverCore reader does; every `Facts` of every tick is built by the
// glue's pure half (ApplyConfig, RollUpParty, ReadLeadFacts, ReadFightFacts, ReadStepFacts). It then checks:
//   * each scenario (happy, rest, death, wipe, pack, hop, critter) walks the plan to its end (state Done, step 84 of 84) or, for wipe, through the revive;
//   * every field the coverage table (forever/docs/RUN-S6-F-FIELDS.tsv) calls skipped, never or notknown is still its `Facts()` default after every tick of
//     every scenario (an unfilled field stays the safe default: the proof of "the 86 stay unfilled");
//   * the fields the table calls filled / config / forced and that the scenarios changed from the default are listed (the rest are core-only reads the
//     scripted world cannot exercise, or equal their default in these scenarios).
// It prints the per-tick cost of the glue's own work (microseconds, no Tick) and exits non-zero on any failure.
#include "forever/src/host/run/TbRunFactsPure.h"
#include "runtime/DecisionCaptureFields.gen.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <type_traits>
#include <utility>

using namespace TortoiseBots;
using namespace TortoiseBots::DungeonRun;
namespace fx = TortoiseBots::run::facts;

namespace
{
// ---- field comparison against Facts() (the X-macro list of the decision capture, declaration order) ----
template <class T, class = void>
struct HasSize : std::false_type {};
template <class T>
struct HasSize<T, std::void_t<decltype(std::declval<T const&>().size())>> : std::true_type {};

template <class T>
bool Differs(T const& a, T const& b)
{
    if constexpr (std::is_same_v<T, std::string>)
        return a != b;
    else if constexpr (HasSize<T>::value)
        return a.size() != b.size();
    else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>)
        return !(a == b);
    else if constexpr (std::is_array_v<T>)
        return std::memcmp(&a, &b, sizeof(T)) != 0;
    else
        return false;
}
bool Differs(UnitFact const& a, UnitFact const& b) { return a.guid != b.guid || a.entry != b.entry; }
bool Differs(PullReadIn const& a, PullReadIn const& b) { return a.fromPoint != b.fromPoint || a.hasSpawn != b.hasSpawn; }
bool Differs(RaidFacts const& a, RaidFacts const& b) { return a.on != b.on; }

std::set<std::string>& Changed()
{
    static std::set<std::string> changed;
    return changed;
}

void NoteChanged(Facts const& f)
{
    static Facts const defaults;
#define TB_NOTE(name) if (Differs(f.name, defaults.name)) Changed().insert(#name);
    TB_DCAP_FIELDS_Facts(TB_NOTE)
#undef TB_NOTE
    if (f.pointLiquid)
        Changed().insert("pointLiquid");
    if (f.lootAheadPackUnits)
        Changed().insert("lootAheadPackUnits");
}

// ---- the plan, from the exported rows (forever/tools/facts_rfc_rows.py) ----
std::vector<std::string> Split(std::string const& s, char c)
{
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s)
        if (ch == c) { out.push_back(cur); cur.clear(); }
        else cur += ch;
    out.push_back(cur);
    return out;
}

std::shared_ptr<ai::DungeonPlanTable> LoadPlan(char const* path, std::string& name)
{
    auto table = std::make_shared<ai::DungeonPlanTable>();
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line))
    {
        auto c = Split(line, '\t');
        if (c.empty()) continue;
        if (c[0] == "plan")
        {
            name = c[1];
            table->AddPlan(c[1], std::uint32_t(std::stoul(c[2])));
            std::string err;
            table->SetUnits(c[1], c[3], c[4], c[5], c[6], err);
        }
        else if (c[0] == "leg")
            table->AddLeg(c[1], std::uint8_t(std::stoul(c[2])), c[3]);
        else if (c[0] == "step")
        {
            PlanStep step;
            step.leg = std::uint8_t(std::stoul(c[2]));
            step.seq = std::uint16_t(std::stoul(c[3]));
            ai::ParsePlanStepRowKind(c[4], step.kind, step.exactLaunch, step.openProof);
            step.entry = std::uint32_t(std::stoul(c[5]));
            step.x = std::stof(c[6]); step.y = std::stof(c[7]); step.z = std::stof(c[8]);
            step.radius = std::stof(c[9]);
            step.item = std::uint32_t(std::stoul(c[10]));
            step.param = std::uint32_t(std::stoul(c[11]));
            step.flags = std::uint32_t(std::stoul(c[12]));
            step.timeoutS = std::uint16_t(std::stoul(c[13]));
            step.label = c[15];
            auto refusal = ai::ParsePlanEntries(c[14], step.entries) ? table->AddStep(c[1], step) : ai::PlanStepRefusal::BadEntries;
            if (refusal != ai::PlanStepRefusal::None)
                std::fprintf(stderr, "step refused: %s leg %s seq %s\n", c[1].c_str(), c[2].c_str(), c[3].c_str());
        }
        else if (c[0] == "boss")
            table->AddBoss(std::uint32_t(std::stoul(c[1])), std::uint32_t(std::stoul(c[2])));
    }
    table->Seal();
    return table;
}

float Dist2(float ax, float ay, float bx, float by) { return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by)); }
float Dist3(float ax, float ay, float az, float bx, float by, float bz) { return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz)); }

// ---- the scripted world ----
struct Mob
{
    std::uint64_t handle = 0;
    std::uint32_t entry = 0;
    float x = 0, y = 0, z = 0;
    bool alive = true;
    bool ownWaypoint = false;
    bool boss = false;
    bool critter = false;
    bool spectator = false; // stands near the pull but never joins the fight: the skipped pack of the same entry
    bool packSpawn = false; // one of the step's own unit rows matched to a spawn: the pack-clear hold reads it
    bool stealthed = false; // carries a stealth or invisibility aura (the gallery Spectres' Greater Invisibility 16380)
    bool evading = false;   // running home (ObserveCreature: IsInEvadeMode): not attackable, never pulled
    bool attackable = true; // the party may attack it (IsValidAttackTarget: see UnitFact::attackable)
    bool inCombat = false;  // the creature itself is in combat
    bool spawnLoaded = true; // false: no creature stands on the spawn (its body is gone)
    bool respawnPending = false; // ... and the map says it is waiting to respawn
    // a wait_clear guard: the creature's own DB spawn (the row guards that spawn wherever the creature has walked)
    bool clearGuard = false;
    float clearSpawnX = 0, clearSpawnY = 0, clearSpawnZ = 0;
    bool followsWaypointLeader = false; // a formation member whose living leader walks a waypoint route
    // a fleeing unit read at low health (ObserveCreature: Unit::HasUnitState(UNIT_STATE_FLEEING) and the health percent),
    // whose DB spawn lies at the step's point (the row's own pack running home)
    bool fleeing = false;
    float healthPct = 100.0f;
    bool homeAtStep = false;
    // a wait_clear guard spawn the spawn index lists inside the row's radius (CoreStepWorld::WaitClearSpawns reads it by spawn id)
    std::uint32_t waitSpawnId = 0;
    // the spawn's own creature_addon path (CoreStepWorld::PackSpawns / WaitClearSpawns: GetCreatureAddon(spawnId)->PathId)
    bool walksPath = false;
    // the formation it walks in (FormationOf: its group leader's handle; 0: none, it reads as its own handle)
    std::uint64_t formation = 0;
    // the leader's spawn id of that formation (the chase veto's exemption: a joiner with no unit row is the row's too)
    std::uint32_t formationSpawn = 0;
};

class ScriptWorld : public fx::StepWorld
{
public:
    // The host's pack scans (TbRunFacts.cpp ReadRescueFacts / ReadCorpseFacts): while the run asks for a read (Run::rescueScanWanted,
    // Run::corpseScanWanted) the facts carry the living hostile scripted units around the asked point with their aggro reach, one grid read
    // like the core's. A full wipe's return lands on a point only once it has this read (a return with no read is refused: the 12-04 wipe
    // return, #828, pauses "every recent point is held by hostiles"), so a scenario that wipes needs the world to answer it.
    void AnswerScans(Run const& r, Facts& f) const
    {
        auto reachesAround = [this](float px, float py, float pz, float range, std::vector<StandPackReach>& out)
        {
            for (Mob const& m : mobs)
            {
                if (!m.alive || m.critter || Dist3(m.x, m.y, m.z, px, py, pz) > range)
                    continue;
                StandPackReach reach;
                reach.guid = m.handle;
                reach.entry = m.entry;
                reach.x = m.x;
                reach.y = m.y;
                reach.z = m.z;
                reach.reachYd = 20.0f;
                out.push_back(reach);
            }
        };
        if (r.rescueScanWanted)
        {
            reachesAround(r.rescueScanX, r.rescueScanY, r.rescueScanZ, kRescueScanYd, f.rescueReach);
            f.rescueRead = true;
            f.rescueReadX = r.rescueScanX;
            f.rescueReadY = r.rescueScanY;
            f.rescueReadZ = r.rescueScanZ;
        }
        if (r.corpseScanWanted)
        {
            reachesAround(r.corpseScanX, r.corpseScanY, r.corpseScanZ, kCorpseScanYd, f.corpseReach);
            f.corpseRead = true;
        }
    }

    std::string scn = "happy";
    float x = 0, y = 0, z = 0;                  // the lead
    float tx = 0, ty = 0, tz = 0;
    bool walking = false;
    int fightTicks = 0;
    int mana = 100, health = 100;
    int pullsSeen = 0;
    int dead = 0;                               // dead dps bots
    bool wiped = false, wipedOnce = false;
    std::vector<Mob> mobs;
    std::size_t mobsStep = std::size_t(-1);
    std::uint64_t nextHandle = 1000;
    std::set<std::string> notKnown;
    std::uint32_t pathQueries = 0;
    PlanStep const* step = nullptr;             // the step the mobs belong to
    std::size_t stepIndex = 0;
    bool bossDead = false;
    bool critterAdded = false;

    void Prepare(Run const& r)
    {
        step = Current(r);
        stepIndex = r.step;
        if (mobsStep == r.step)
            return;
        mobsStep = r.step;
        mobs.clear();
        bossDead = false;
        if (!step || (step->kind != ai::PlanStepKind::Pull && step->kind != ai::PlanStepKind::Boss))
            return;
        std::vector<std::uint32_t> entries = step->entries;
        if (step->kind == ai::PlanStepKind::Boss && step->entry)
            entries = { step->entry };
        int n = 0;
        for (std::uint32_t e : entries)
        {
            Mob m;
            m.handle = nextHandle++;
            m.entry = e;
            m.x = step->x + float(n) * 2.0f; m.y = step->y; m.z = step->z;
            m.boss = step->kind == ai::PlanStepKind::Boss;
            m.packSpawn = step->kind == ai::PlanStepKind::Pull;
            mobs.push_back(m);
            ++n;
        }
        if (scn == "pack" && step->kind == ai::PlanStepKind::Pull)
        {
            // a patroller 25 yd out, a unit of the pack 12 yd out (residue band), a unit of the same entry 40 yd out
            // that never joins the fight (a skipped pack's: left alone, spawned elsewhere)
            for (int k = 0; k < 3; ++k)
            {
                Mob m;
                m.handle = nextHandle++;
                m.entry = entries.front();
                m.x = step->x + (k == 0 ? 25.0f : k == 1 ? step->radius + 5.0f : step->radius + 45.0f); m.y = step->y; m.z = step->z;
                m.ownWaypoint = k == 0;
                m.spectator = k == 2;
                mobs.push_back(m);
            }
        }
        if (scn == "critter" && step->kind == ai::PlanStepKind::Pull && !critterAdded)
        {
            // A Black Rat (2110, 1 hp critter) beside the pull: the party stays in combat with it after the pull's units die.
            Mob rat;
            rat.handle = nextHandle++;
            rat.entry = 2110;
            rat.x = step->x + 28.0f; rat.y = step->y; rat.z = step->z;
            rat.critter = true;
            mobs.push_back(rat);
            critterAdded = true;
        }
    }

    // ---- StepWorld ----
    fx::PathObs PathFromLead(float px, float py, float pz) override
    {
        ++pathQueries;
        fx::PathObs p;
        p.valid = true;
        p.points = { PathPoint{ x, y, z }, PathPoint{ (x + px) / 2, (y + py) / 2, (z + pz) / 2 }, PathPoint{ px, py, pz } };
        p.endX = px; p.endY = py; p.endZ = pz;
        p.lengthYd = std::sqrt((px - x) * (px - x) + (py - y) * (py - y) + (pz - z) * (pz - z));
        return p;
    }
    bool LeadSees(float px, float py, float) override { return Dist2(x, y, px, py) < 60.0f; }
    std::vector<fx::CreatureObs> CreaturesOfEntry(std::uint32_t entry, float range) override
    {
        std::vector<fx::CreatureObs> out;
        for (Mob const& m : mobs)
        {
            if (m.entry != entry || Dist2(x, y, m.x, m.y) > range)
                continue;
            fx::CreatureObs c;
            c.handle = m.handle; c.entry = m.entry; c.alive = m.alive;
            c.x = m.x; c.y = m.y; c.z = m.z;
            c.distLead = std::sqrt((x - m.x) * (x - m.x) + (y - m.y) * (y - m.y));
            c.hasSpawn = !m.ownWaypoint; c.spawnX = m.x; c.spawnY = m.y; c.spawnZ = m.z;
            if (m.homeAtStep && step)
            {
                c.spawnX = step->x; c.spawnY = step->y; c.spawnZ = step->z;
            }
            c.ownWaypoint = m.ownWaypoint;
            c.formation = m.formation ? m.formation : m.handle;
            c.fleeing = m.fleeing;
            c.evading = m.evading;
            c.hostile = true; c.attackable = m.attackable; c.normalRank = !m.boss; c.level = 17; c.healthPct = m.healthPct;
            out.push_back(c);
        }
        return out;
    }
    bool OwnBoss(ai::PlanStep const& s, fx::OwnBossObs& out) override
    {
        if (mobs.empty() || !mobs[0].boss)
            return false;
        out.known = true;
        out.loaded = true;
        out.alive = mobs[0].alive;
        out.entry = mobs[0].entry;
        out.handle = mobs[0].handle;
        out.x = mobs[0].x; out.y = mobs[0].y; out.z = mobs[0].z;
        out.rowX = s.x; out.rowY = s.y;
        return true;
    }
    bool BossSpawns(ai::PlanStep const&, std::vector<fx::BossSpawnObs>& out) override
    {
        for (Mob const& m : mobs)
            if (m.boss)
            {
                fx::BossSpawnObs o;
                o.handle = m.handle; o.isOwn = true; o.loaded = true; o.alive = m.alive; o.entry = m.entry; o.x = m.x; o.y = m.y; o.z = m.z;
                out.push_back(o);
            }
        return !out.empty();
    }
    // The loot row's candidate corpses (CoreStepWorld::LootCorpses): known only when the scenario scripts them.
    bool lootCorpsesKnown = false;
    bool lootChest = false;
    bool LootObjectAtPoint(ai::PlanStep const&) override { return lootChest; }
    std::vector<DungeonRun::LootCandFact> lootCorpses;
    bool LootCorpses(ai::PlanStep const&, std::vector<DungeonRun::LootCandFact>& out) override
    {
        if (!lootCorpsesKnown)
            return false;
        out = lootCorpses;
        return true;
    }
    bool BossPatrol(ai::PlanStep const& s, std::uint32_t& cycleMs) override
    {
        if (!step || step->kind != ai::PlanStepKind::Boss || step->entry != s.entry)
            return false;
        cycleMs = 60000;
        return true;
    }
    bool PackSpawns(std::vector<fx::PackSpawnFact>& out) override
    {
        for (Mob const& m : mobs)
        {
            if (!m.packSpawn)
                continue;
            if (!m.spawnLoaded && !m.respawnPending)
                continue; // the map does not know this spawn: unread, never dead
            fx::PackSpawnFact s;
            s.spawnId = std::uint32_t(m.handle);
            s.entry = m.entry;
            s.role = m.ownWaypoint ? "patrol" : "pack";
            s.alive = m.spawnLoaded && m.alive;
            s.guid = m.spawnLoaded ? m.handle : 0;
            s.hostile = m.spawnLoaded;
            s.attackable = m.spawnLoaded;
            s.walksPath = m.walksPath;
            out.push_back(s);
        }
        return !out.empty();
    }
    // A stand-pull pull row's own spawns, the way CoreStepWorld::StandPullOwn fills them: each pack spawn's formation, alive
    // while any member of it is (CreatureGroup::HasAliveMembers); a spawn whose body is gone is not listed. The spawn ids are
    // its pack spawns' (the row's own creatures), the formation ids their formations' leaders'.
    bool StandPullOwn(ai::PlanStep const& step, std::vector<fx::StandPullOwnObs>& out,
        std::vector<std::uint32_t>& spawnIds, std::vector<std::uint32_t>& formationSpawnIds) override
    {
        for (Mob const& m : mobs)
        {
            if (m.packSpawn && !m.spawnLoaded && !m.respawnPending)
            {
                // No body and no respawn pending: the host's unread own spawn (its grid is not loaded)
                spawnIds.push_back(std::uint32_t(m.handle));
                fx::StandPullOwnObs unread;
                unread.unread = true;
                out.push_back(unread);
                continue;
            }
            if (m.packSpawn && !m.spawnLoaded && m.respawnPending)
            {
                // Dead, body despawned (respawn pending): the host reads its configured formation (ReadFormationStealth); a
                // living member of it that is visible or not loaded blocks the pass, the way an unread spawn does.
                spawnIds.push_back(std::uint32_t(m.handle));
                bool visibleOrUnknown = false;
                for (Mob const& other : mobs)
                    if (&other != &m && (other.formation ? other.formation : other.handle) == (m.formation ? m.formation : m.handle))
                        visibleOrUnknown = visibleOrUnknown || (!other.spawnLoaded ? !other.respawnPending
                                                                                    : other.alive && (!other.stealthed || other.inCombat));
                bool anyAliveStealthed = false;
                for (Mob const& other : mobs)
                    if (&other != &m && other.spawnLoaded && other.alive &&
                        (other.formation ? other.formation : other.handle) == (m.formation ? m.formation : m.handle))
                        anyAliveStealthed = true;
                if (visibleOrUnknown)
                {
                    fx::StandPullOwnObs unread;
                    unread.unread = true;
                    out.push_back(unread);
                }
                else if (anyAliveStealthed)
                {
                    // Every living member stealthed: observed through one of them (CoreStepWorld::StandPullOwn's despawn branch)
                    fx::StandPullOwnObs o;
                    o.formation = m.formation ? m.formation : m.handle;
                    o.alive = o.bodyAlive = o.stealthed = o.formationStealthed = true;
                    for (Mob const& other : mobs)
                        if (&other != &m && other.spawnLoaded && other.alive &&
                            (other.formation ? other.formation : other.handle) == o.formation)
                        {
                            float const d = fx::Dist3(other.x, other.y, other.z, step.x, step.y, step.z);
                            if (o.distPoint < 0.0f || d < o.distPoint)
                                o.distPoint = d;
                        }
                    out.push_back(o);
                }
                continue;
            }
            if (!m.packSpawn || !m.spawnLoaded)
                continue;
            spawnIds.push_back(std::uint32_t(m.handle));
            if (m.formationSpawn &&
                std::find(formationSpawnIds.begin(), formationSpawnIds.end(), m.formationSpawn) == formationSpawnIds.end())
                formationSpawnIds.push_back(m.formationSpawn);
            fx::StandPullOwnObs o;
            o.formation = m.formation ? m.formation : m.handle;
            o.bodyAlive = m.alive;
            if (m.alive)
                o.distPoint = fx::Dist3(m.x, m.y, m.z, step.x, step.y, step.z);
            o.stealthed = m.stealthed;
            o.inCombat = m.inCombat;
            // The whole formation, escorts the row does not list included (the host's FormationAllStealthed).
            bool anyAlive = false, allStealth = true;
            for (Mob const& other : mobs)
            {
                if ((other.formation ? other.formation : other.handle) != o.formation)
                    continue;
                if (!other.spawnLoaded)
                {
                    allStealth = allStealth && other.respawnPending; // no body, no respawn pending: unknown, not stealthed
                    continue;
                }
                if (!other.alive)
                    continue;
                anyAlive = true;
                allStealth = allStealth && other.stealthed && !other.inCombat;
            }
            o.formationStealthed = anyAlive && allStealth;
            for (Mob const& other : mobs)
                o.alive = o.alive || (other.alive && (other.formation ? other.formation : other.handle) == o.formation);
            out.push_back(o);
        }
        return !out.empty();
    }
    // wait_clear: the row's guard spawns by spawn id, the way CoreStepWorld::WaitClearSpawns fills them (Map::GetCreatureBySpawnId
    // for the creature, the spawn's role empty for an indexed spawn; a spawn on its own waypoint path is never listed).
    bool WaitClearSpawns(ai::PlanStep const&, std::vector<fx::PackSpawnFact>& out) override
    {
        for (Mob const& m : mobs)
        {
            if (!m.waitSpawnId)
                continue;
            fx::PackSpawnFact s;
            s.spawnId = m.waitSpawnId;
            s.entry = m.entry;
            s.alive = m.alive;
            s.guid = m.handle;
            s.hostile = true;
            s.attackable = true;
            out.push_back(s);
        }
        return !out.empty();
    }
    float clearRange = -1.0f;
    void ClearHostiles(float range, std::vector<fx::ClearObs>& out) override
    {
        clearRange = range;
        for (Mob const& m : mobs)
        {
            if (!m.clearGuard || !m.alive || Dist2(x, y, m.x, m.y) > range)
                continue;
            fx::ClearObs o;
            o.x = m.x; o.y = m.y; o.z = m.z;
            o.entry = m.entry;
            o.hasSpawn = true;
            o.spawnX = m.clearSpawnX; o.spawnY = m.clearSpawnY; o.spawnZ = m.clearSpawnZ;
            o.ownWaypoint = m.ownWaypoint;
            o.followsWaypointLeader = m.followsWaypointLeader;
            out.push_back(o);
        }
    }
    void HopCandidates(float range, float cx, float cy, float, std::vector<fx::HopObs>& out) override
    {
        if (scn != "hop")
            return;
        // a hostile 6 yd from the hop point, in sight, path read (complete): the policy must list it as a hop unit
        fx::HopObs h;
        h.handle = 7777; h.entry = 11520; h.x = cx + 6; h.y = cy; h.z = z;
        h.distLead = Dist2(x, y, h.x, h.y);
        if (h.distLead > range)
            return;
        h.los = true; h.pathRead = true; h.attackable = true;
        h.endX = h.x; h.endY = h.y; h.endZ = h.z; h.pathYd = h.distLead; h.straightYd = h.distLead;
        out.push_back(h);
    }
    bool GroundUnder(fx::CreatureObs const&, float, float&) override { return false; }
    void HostilesNear(float, std::vector<fx::ForwardObs>& out) override
    {
        for (Mob const& m : mobs)
            if (m.alive && !m.critter)
                out.push_back(fx::ForwardObs{ m.entry, m.x, m.y, m.z, 20.0f });
    }
    void NotKnown(char const* field) override { notKnown.insert(field); }
};

// One tick's Facts, the way TbRunFacts.cpp builds them: the pure half only (the world reads are the scripted world's).
void BuildFacts(Facts& f, ScriptWorld& w, Run const& r)
{
    fx::Config cfg;
    cfg.fightForward = true;
    cfg.lightRest = true;
    cfg.packClearMarginYd = 10.0f;
    cfg.packClearRepulls = 3;
    cfg.nearWipeStop = 2;
    cfg.nearWipeStopMinutes = 10;
    cfg.linkedDeath = true;                 // a conf value the glue copies
    cfg.nearWipeStopParty = true;
    cfg.walkBackAfterWonFight = true;
    cfg.retreatAt2Dead = true;
    fx::ApplyConfig(f, cfg);

    char const* names[5] = { "Mtank", "Mpriest", "Mdpsa", "Mdpsb", "Mdpsc" };
    bool partnerAlive = false, partnersAmbient = true;
    for (Mob const& m : w.mobs)
        if (m.alive)
        {
            partnerAlive = true;
            if (!m.critter)
                partnersAmbient = false;
        }
    std::vector<fx::CombatPartners> partners;
    std::vector<fx::PartyEntry> party;
    for (int i = 0; i < 5; ++i)
    {
        fx::PartyEntry e;
        e.name = names[i];
        e.isLead = i == 0;
        e.present = true;
        e.alive = !(w.wiped || (w.scn == "death" && w.dead > 0 && i == 3));
        if (w.scn == "wipe-absent" && i == 4)
            e.present = false;
        e.inCombat = w.fightTicks > 0;
        e.eating = r.phase == Phase::Rest && i == 1;
        e.healer = i == 1;
        e.dps = i >= 2;
        e.canResurrect = i == 1;
        e.usesMana = i == 1 || i == 0;
        e.healthPct = std::uint32_t(w.health);
        e.manaPct = std::uint32_t(w.mana);
        MemberFact& m = e.fact;
        m.name = e.name;
        m.yd = i == 0 ? 0.0f : 4.0f + float(i);
        m.x = w.x + m.yd; m.y = w.y; m.z = w.z;
        m.inCombat = e.inCombat;
        m.tank = i == 0; m.healer = i == 1; m.core = i < 2; m.level = 18; m.healerSight = true;
        m.actedMs = e.inCombat ? 0u : 0xFFFFFFFFu;
        party.push_back(e);
        fx::CombatPartners b;
        b.inCombat = e.inCombat;
        b.read = partnerAlive;
        b.allAmbient = partnersAmbient;
        partners.push_back(b);
    }
    fx::RollUpParty(f, party);

    fx::LeadObs lo;
    lo.alive = !w.wiped;
    lo.x = w.x; lo.y = w.y; lo.z = w.z;
    lo.name = "Mtank";
    lo.moving = w.walking;
    lo.ground.mmapLoaded = true; lo.ground.mapFloorZ = w.z;
    lo.guardRead = f.anyInCombat;
    lo.isTank = true; lo.staying = !w.walking;
    lo.resting = r.phase == Phase::Rest;
    lo.iconsRead = true;
    lo.icons[7] = w.fightTicks > 0 ? 1000 : 0;
    if (f.anyInCombat)
    {
        lo.stayKnown = true; lo.stayX = w.x; lo.stayY = w.y; lo.stayZ = w.z;
        lo.hit = true; lo.hasAttacker = true; lo.attacker.guid = 1000; lo.attacker.entry = 11318; lo.attacker.hitting = true;
        lo.reaching = w.fightTicks == 4; lo.reachAggro = 1;
        lo.inWater = false; lo.casting = true; lo.moveFailed = false; lo.moveFailReason = "none";
    }
    f.pointLiquid = [](float, float, float) { return false; };       // set by the core reader (terrain liquid status)
    f.lootAheadPackUnits = [](float, float, float, float, std::vector<DungeonRun::LootAheadPackUnit>&) {}; // set by the core reader
    // set by the core reader (TbRunFacts.cpp pointFloorZ: the walkable height under the point); the scripted dungeon is flat at the plan's z, which
    // is what a wipe's return needs to judge a landing point dry and on its floor (SkipLandingDry)
    f.pointFloorZ = [](float, float, float z) { return z; };
    std::vector<fx::EngagedObs> engaged;
    if (f.anyInCombat)
    {
        for (Mob const& m : w.mobs)
            if (m.alive && !m.spectator)
            {
                fx::EngagedObs e;
                e.handle = m.handle; e.entry = m.entry; e.x = m.x; e.y = m.y; e.z = m.z; e.distLead = Dist2(w.x, w.y, m.x, m.y);
                e.creature = true;
                e.health = e.maxHealth = 100;
                if (m.critter)
                {
                    e.creatureType = kCreatureCritter;
                    e.health = e.maxHealth = 1;
                }
                e.partyHits = true; e.hitsParty = true;
                engaged.push_back(e);
            }
        std::vector<OwnUnitFact> own;
        for (std::uint64_t h : r.ownFightGuids)
        {
            OwnUnitFact o;
            o.guid = h;
            o.state = OwnUnitState::Unknown; // a handle the glue cannot resolve stays unknown, never alive
            for (Mob const& m : w.mobs)
                if (m.handle == h)
                    o.state = m.alive ? OwnUnitState::Alive : OwnUnitState::Dead;
            own.push_back(o);
        }
        fx::ReadFightFacts(f, r.plan, engaged, &own, nullptr, true, fx::CritterOnlyCombat(partners));
    }
    // The glue resolves the step's own fight record every tick, in and out of combat (ReadStep); the scripted world
    // answers it from its mobs the same way.
    if (!r.stepOwnFought.empty())
    {
        f.stepFightRead = true;
        for (std::uint64_t h : r.stepOwnFought)
        {
            OwnUnitFact o;
            o.guid = h;
            o.state = OwnUnitState::Unknown; // a handle the glue cannot resolve stays unknown, never alive
            for (Mob const& m : w.mobs)
                if (m.handle == h)
                    o.state = m.alive ? OwnUnitState::Alive : OwnUnitState::Dead;
            f.stepFightUnits.push_back(o);
        }
    }
    fx::ReadLeadFacts(f, lo);
}

struct Result
{
    std::size_t step = 0;
    State state = State::Running;
    int ticks = 0;
    bool done = false;
    std::map<std::string, int> orders;
    std::uint64_t fillUs = 0, maxUs = 0;
    std::uint32_t paths = 0;
};

Result RunScenario(ai::DungeonPlan const* plan, std::string const& scn, int maxTicks)
{
    ScriptWorld w;
    w.scn = scn;
    Run r = Start(plan);
    DungeonRun::MoveProbeCache probe;
    Result res;
    std::uint64_t samples = 0;
    for (int tick = 0; tick < maxTicks && !res.done; ++tick)
    {
        w.Prepare(r);
        Facts f;
        auto const t0 = std::chrono::steady_clock::now();
        BuildFacts(f, w, r);
        fx::LeadView lead;
        lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = !w.wiped; lead.mapId = plan->map;
        fx::ReadStepFacts(f, r, lead, probe, w);
        w.AnswerScans(r, f);
        auto const us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        res.fillUs += std::uint64_t(us);
        res.maxUs = std::max<std::uint64_t>(res.maxUs, std::uint64_t(us));
        ++samples;
        NoteChanged(f);

        std::string order = Tick(r, f, kTickMs);
        if (r.approachStandWanted)
        {
            PlanStep const* cur = Current(r);
            ApproachStandFound(r, f, true, cur ? cur->x - 20.0f : 0, cur ? cur->y : 0, cur ? cur->z : 0);
        }
        if (r.stallStandInWanted)
        {
            PlanStep const* cur = Current(r);
            StallStandIn(r, true, cur ? cur->x : 0, cur ? cur->y : 0, cur ? cur->z : 0);
        }
        (void)SpeedRateNow(r, f, kTickMs);

        if (!order.empty())
            ++res.orders[order.substr(0, order.find(' '))];
        std::istringstream os(order);
        std::string verb;
        os >> verb;
        PlanStep const* before = w.step;
        if (verb == "move")
        {
            os >> w.tx >> w.ty >> w.tz;
            w.walking = true;
        }
        else if (verb == "rescue")
        {
            // "rescue from <x y z> to <x y z> [skip]" is the lead bot's teleport (a full wipe's return, an approach skip), "rescue <name> from ..." a
            // member's, which the scripted party follows the lead through: the lead lands on the point the order names
            std::string tok;
            std::vector<std::string> toks;
            while (os >> tok)
                toks.push_back(tok);
            if (!toks.empty() && toks[0] == "from")
                for (std::size_t i = 0; i + 3 < toks.size(); ++i)
                    if (toks[i] == "to")
                    {
                        w.x = std::stof(toks[i + 1]);
                        w.y = std::stof(toks[i + 2]);
                        w.z = std::stof(toks[i + 3]);
                        w.walking = false;
                        break;
                    }
        }
        else if (verb == "pull" || verb == "pullback")
        {
            w.fightTicks = 4;
            w.walking = false;
            // the policy remembers its own fight's units by the handle the facts carried (Run::ownFightGuids is filled by the policy itself)
        }
        if (w.walking)
        {
            float const d = Dist2(w.x, w.y, w.tx, w.ty);
            if (d <= 14.0f) { w.x = w.tx; w.y = w.ty; w.z = w.tz; w.walking = false; }
            else { w.x += (w.tx - w.x) / d * 14.0f; w.y += (w.ty - w.y) / d * 14.0f; w.z = w.tz; }
        }
        if (verb == "revive")
        {
            w.dead = 0;
            if (w.wiped) { w.wiped = false; w.x = 0; w.y = 0; w.z = 0; w.walking = false; }
        }
        if (w.fightTicks > 0 && --w.fightTicks == 0)
        {
            ++w.pullsSeen;
            // A member dies on every sixth pull and is revived: 8 member deaths within 5 minutes pause the run at a back-off (#890, the party is
            // not clearing it), and the scenario's old one death in three pulls reached it at step 61, so the scripted rate stays under it
            if (scn == "death" && w.pullsSeen % 6 == 0)
                w.dead = 1;
            if (scn == "wipe" && before && before->kind == ai::PlanStepKind::Boss && !w.wipedOnce)
                w.wiped = true, w.wipedOnce = true;
            if (scn == "rest")
                w.mana = 20, w.health = 50;
            else
                w.mana = 55;
            for (Mob& m : w.mobs)
                if (!m.critter && w.step && Dist2(m.x, m.y, w.step->x, w.step->y) <= w.step->radius + 30.0f)
                    m.alive = false;
            if (scn == "critter")
                for (Mob const& m : w.mobs)
                    if (m.critter && m.alive)
                    {
                        // The party stays in combat with the rat beside the finished pull: the read must end the fight.
                        w.fightTicks = 1;
                        break;
                    }
        }
        if (verb == "rest" || r.phase == Phase::Rest)
        {
            w.mana = std::min(100, w.mana + 15);
            w.health = std::min(100, w.health + 15);
        }
        if (scn == "critter" && r.step != w.stepIndex)
        {
            // The rat's step is behind the run: the world's combat flag goes with it.
            w.fightTicks = 0;
        }
        res.ticks = tick + 1;
        if (r.state == State::Done || r.state == State::Paused)
        {
            res.done = true;
            if (r.state == State::Paused)
                std::fprintf(stderr, "  [%s] paused at step %zu: %s\n", scn.c_str(), r.step, r.note.c_str());
        }
    }
    res.step = r.step;
    res.state = r.state;
    res.paths = w.pathQueries;
    for (std::string const& n : w.notKnown)
        Changed().insert("(notknown) " + n);
    if (samples)
        res.fillUs /= samples;
    return res;
}

// ---- direct checks of the reads a scenario does not reach on its own (the policy asks for them only in rare states) ----
void DirectChecks(ai::DungeonPlan const* plan, std::vector<std::string>& failures)
{
    std::size_t firstPull = 0, firstMove = 0, firstBoss = 0;
    for (std::size_t i = plan->steps.size(); i-- > 0;)
    {
        if (plan->steps[i].kind == ai::PlanStepKind::Pull) firstPull = i;
        if (plan->steps[i].kind == ai::PlanStepKind::Move) firstMove = i;
        if (plan->steps[i].kind == ai::PlanStepKind::Boss) firstBoss = i;
    }
    // forward / shortcut / anchor: the policy asked on the previous tick
    {
        ScriptWorld w;
        Run r = Start(plan);
        r.step = firstMove;
        w.Prepare(r);
        w.x = plan->steps[firstMove].x; w.y = plan->steps[firstMove].y; w.z = plan->steps[firstMove].z;
        r.fightForwardWanted = firstPull;
        r.shortcutWanted = firstMove;
        r.anchorPathWanted = true; r.anchorKnown = true; r.anchorX = w.x + 5; r.anchorY = w.y; r.anchorZ = w.z;
        w.mobs.push_back(Mob{ 4000, 11318, plan->steps[firstPull].x + 3, plan->steps[firstPull].y, plan->steps[firstPull].z, true, false, false });
        Facts f;
        fx::LeadView lead; lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = true; lead.mapId = plan->map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        if (!(f.forwardRead && f.forwardFor == firstPull && f.shortcutRead && f.shortcutFor == firstMove && f.anchorPathRead && f.anchorReachable))
            failures.push_back("forward / shortcut / anchor reads were not filled");
    }
    // an unreadable path: leadPathGood false, no hop (never a direct walk), anchor not reachable
    {
        struct Blind : ScriptWorld { fx::PathObs PathFromLead(float, float, float) override { return fx::PathObs(); } };
        Blind w;
        Run r = Start(plan);
        r.step = firstMove;
        r.anchorPathWanted = true; r.anchorKnown = true;
        w.Prepare(r);
        w.x = plan->steps[firstMove].x - 100; w.y = plan->steps[firstMove].y; w.z = plan->steps[firstMove].z;
        Facts f;
        fx::LeadView lead; lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = true; lead.mapId = plan->map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        if (f.approachKnown || f.leadPathGood || f.anchorReachable || !f.approachRead)
            failures.push_back("an unreadable path must give approachKnown=false, leadPathGood=false, anchorReachable=false");
    }
    // an island (no path from the lead's spot) and a walk back's path that ends short
    {
        struct NoWay : ScriptWorld
        {
            fx::PathObs PathFromLead(float px, float py, float pz) override
            {
                fx::PathObs p;
                p.valid = true; p.noPath = true; p.endX = x; p.endY = y; p.endZ = z;
                (void)px; (void)py; (void)pz;
                return p;
            }
        };
        NoWay w;
        Run r = Start(plan);
        r.step = firstMove;
        w.Prepare(r);
        w.x = plan->steps[firstMove].x - 30; w.y = plan->steps[firstMove].y; w.z = plan->steps[firstMove].z;
        Facts f;
        fx::LeadView lead; lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = true; lead.mapId = plan->map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        if (!f.leadIsland || f.leadPathGood)
            failures.push_back("a lead with no path from its spot must read island, not good path");
        NoWay w2;
        Run r2 = Start(plan);
        r2.step = firstMove + 1; r2.walkBack = true; r2.walkBackDirect = true; r2.walkBackIdx = firstMove;
        w2.Prepare(r2);
        w2.x = plan->steps[firstMove].x - 150; w2.y = plan->steps[firstMove].y; w2.z = plan->steps[firstMove].z;
        Facts g;
        fx::LeadView lead2; lead2.x = w2.x; lead2.y = w2.y; lead2.z = w2.z; lead2.alive = true; lead2.mapId = plan->map;
        DungeonRun::MoveProbeCache probe2;
        fx::ReadStepFacts(g, r2, lead2, probe2, w2);
        NoteChanged(g);
        if (!g.approachIncomplete || g.approachKnown)
            failures.push_back("a walk back whose path ends short must read approachIncomplete");
    }
    // boss search: alive, dead, own dead, not loaded grid, the pool cases (four spawn rows of the entry, one own), and the two orders
    // of a dead-and-gone spawn and a loaded corpse (the corpse must survive the dead-and-gone evidence in either order)
    for (int variant = 0; variant < 10; ++variant)
    {
        ScriptWorld w;
        Run r = Start(plan);
        r.step = firstBoss;
        r.bossSearchWanted = true;
        w.Prepare(r);
        w.x = plan->steps[firstBoss].x; w.y = plan->steps[firstBoss].y; w.z = plan->steps[firstBoss].z;
        if (variant == 1) w.mobs[0].alive = false;
        struct Spawns : ScriptWorld
        {
            int variant = 0;
            bool BossSpawns(ai::PlanStep const& s, std::vector<fx::BossSpawnObs>& out) override
            {
                if (variant >= 8)
                {
                    fx::BossSpawnObs gone;
                    gone.entry = s.entry; gone.loaded = false; gone.gridLoaded = true; gone.respawnPending = true;
                    gone.x = s.x + 80; gone.y = s.y; gone.z = s.z;
                    fx::BossSpawnObs corpse;
                    corpse.entry = s.entry; corpse.handle = 9; corpse.loaded = true; corpse.alive = false;
                    corpse.x = s.x + 40; corpse.y = s.y; corpse.z = s.z;
                    if (variant == 8)
                    {
                        out.push_back(gone);
                        out.push_back(corpse);
                    }
                    else
                    {
                        out.push_back(corpse);
                        out.push_back(gone);
                    }
                    return true;
                }
                if (variant < 4)
                {
                    fx::BossSpawnObs a;
                    a.handle = 9; a.isOwn = variant == 2; a.entry = s.entry; a.x = s.x + 40; a.y = s.y; a.z = s.z;
                    a.loaded = variant != 3; a.gridLoaded = variant != 3; a.alive = variant == 0;
                    out.push_back(a);
                    return true;
                }
                // A pooled boss: four spawn rows, one of them the step's own (row 0). Each case is one reset of the pool.
                for (int i = 0; i < 4; ++i)
                {
                    fx::BossSpawnObs o;
                    o.entry = s.entry; o.isOwn = i == 0; o.x = s.x + 40.0f * float(i); o.y = s.y; o.z = s.z;
                    if (variant == 4)                       // every spot killed, bodies gone
                    {
                        o.loaded = false; o.gridLoaded = false; o.respawnPending = true;
                    }
                    else if (variant == 5)                  // only a non-own spot killed and gone; the own spot never spawned
                    {
                        o.loaded = false; o.gridLoaded = true; o.respawnPending = i == 1;
                    }
                    else if (variant == 6)                  // no spot ever spawned; row 0's grid is not loaded
                    {
                        o.loaded = false; o.gridLoaded = i != 0; o.respawnPending = false;
                    }
                    else                                    // the up spot (a non-own row) lives, at its point
                    {
                        o.loaded = i == 1; o.gridLoaded = true; o.alive = i == 1; o.handle = i == 1 ? 9 : 0;
                    }
                    out.push_back(o);
                }
                return true;
            }
        };
        Spawns sw;
        sw.variant = variant;
        sw.mobs = w.mobs; sw.step = w.step; sw.mobsStep = w.mobsStep; sw.x = w.x; sw.y = w.y; sw.z = w.z;
        Facts f;
        fx::LeadView lead; lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = true; lead.mapId = plan->map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, sw);
        NoteChanged(f);
        bool ok = f.bossSearchRead;
        if (variant == 0) ok = ok && f.bossSearchAlive && f.bossAliveX != 0.0f;
        if (variant == 1) ok = ok && f.bossSearchDead && f.bossSearchCorpseGuid == 9;
        if (variant == 2) ok = ok && f.bossSearchOwnDead;
        if (variant == 3) ok = ok && f.bossSearchUnloaded && !f.bossSearchAlive && !f.bossSearchDead;
        if (variant == 4) ok = ok && f.bossSearchDead && f.bossSearchOwnDead && f.bossSearchCorpseGuid == 0;
        if (variant == 5) ok = ok && f.bossSearchDead && !f.bossSearchOwnDead && !f.bossSearchAlive && !f.bossSearchUnloaded && f.bossSearchCorpseGuid == 0;
        if (variant == 6) ok = ok && !f.bossSearchDead && !f.bossSearchAlive && !f.bossSearchOwnDead && f.bossSearchUnloaded;
        if (variant == 7) ok = ok && f.bossSearchAlive && f.bossSearchAliveEntry == plan->steps[firstBoss].entry && f.bossAliveX == w.x + 40.0f;
        if (variant == 8 || variant == 9)
            ok = ok && f.bossSearchDead && !f.bossSearchOwnDead && f.bossSearchCorpseGuid == 9 && f.bossSearchCorpseX == w.x + 40.0f;
        if (!ok)
            failures.push_back("boss search variant " + std::to_string(variant));
    }
    // the pull row's own spawns (PackSpawns): an alive creature is read, a dead one whose body is gone with its
    // respawn pending is read dead (never alive), and a spawn the map does not know is unread (never counted dead)
    {
        ScriptWorld w;
        Run r = Start(plan);
        r.step = firstPull;
        w.Prepare(r);
        w.x = plan->steps[firstPull].x; w.y = plan->steps[firstPull].y; w.z = plan->steps[firstPull].z;
        std::uint32_t const entry = plan->steps[firstPull].entries.empty() ? 11318 : plan->steps[firstPull].entries.front();
        Mob alive;
        alive.handle = 5001; alive.entry = entry; alive.x = w.x; alive.y = w.y; alive.z = w.z;
        alive.packSpawn = true;
        Mob pending = alive;
        pending.handle = 5002; pending.alive = false; pending.spawnLoaded = false; pending.respawnPending = true;
        Mob unloaded = alive;
        unloaded.handle = 5003; unloaded.alive = false; unloaded.spawnLoaded = false;
        w.mobs = { alive, pending, unloaded };
        Facts f;
        fx::LeadView lead; lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = true; lead.mapId = plan->map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        bool ok = f.stepPackSpawns.size() == 2;
        if (ok)
        {
            PackSpawnFact const& a = f.stepPackSpawns[0];
            PackSpawnFact const& b = f.stepPackSpawns[1];
            ok = a.alive && a.guid == 5001 && a.entry == entry && !b.alive && b.guid == 0 && b.entry == entry;
        }
        if (!ok)
            failures.push_back("pack spawns: a respawn-pending spawn reads dead, an unloaded spawn stays unread");
        else
            std::printf("pack spawns: alive read, respawn pending read dead, unloaded spawn unread: ok\n");
    }
    // the pull read's verdicts on the row's own spawns: a spawn the read classifies as Left is flagged (the pack hold
    // must not wait on a row dev clears at once), and a patrol-role spawn keeps its role for the hold's exclusion
    {
        ScriptWorld w;
        Run r = Start(plan);
        r.step = firstPull;
        w.Prepare(r);
        w.x = plan->steps[firstPull].x; w.y = plan->steps[firstPull].y; w.z = plan->steps[firstPull].z;
        std::uint32_t const entry = plan->steps[firstPull].entries.empty() ? 11318 : plan->steps[firstPull].entries.front();
        Mob left;
        left.handle = 5004; left.entry = entry; left.x = w.x + 38.0f; left.y = w.y; left.z = w.z;
        left.packSpawn = true;
        left.evading = true;      // running home: the away wait must not pull it (StandPullAwayWait holds)
        left.attackable = false;  // ... and not attackable either
        Mob far;
        far.handle = 5005; far.entry = entry; far.x = w.x + 25.0f; far.y = w.y; far.z = w.z;
        far.ownWaypoint = true; far.packSpawn = true;
        w.mobs = { left, far };
        Facts f;
        fx::LeadView lead; lead.x = w.x; lead.y = w.y; lead.z = w.z; lead.alive = true; lead.mapId = plan->map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        bool leftFlag = false, patrolRole = false;
        for (PackSpawnFact const& s : f.stepPackSpawns)
        {
            if (s.guid == 5004)
                leftFlag = s.readLeft;
            if (s.guid == 5005)
                patrolRole = s.role == "patrol";
        }
        if (f.stepPackSpawns.size() != 2 || !leftFlag || !patrolRole)
            failures.push_back("pack spawns: a spawn the read lists as Left is flagged, a patrol-role spawn keeps its role");
        // The read's nearest Left unit (the away wait's own target) keeps the observed eligibility: a unit running home or
        // not attackable is never pulled (an invalid-target refusal marks a living creature unreachable).
        else if (f.packNearestLeft.guid != 5004 || !f.packNearestLeft.evading || f.packNearestLeft.attackable)
            failures.push_back("pack nearest left: the read's evade and attackable flags must carry to StandPullAwayWait");
        else
            std::printf("pack spawns: Left flag and patrol role read, the nearest left's evade and attackable kept: ok\n");
    }
    // a pull row's own walker that did not hold it: the spawn's own creature_addon path (CoreStepWorld::PackSpawns)
    // flags walksPath, so the cleared note names why the row went on without it; the decision is the same either way
    // (walksPath is note-only for a pull row). A spawn dead with its body gone and its respawn pending holds nothing.
    {
        auto clear = [](bool walksPath) {
            ai::DungeonPlan pullPlan;
            PlanStep pull;
            pull.kind = PlanStepKind::Pull;
            pull.x = 0.0f; pull.y = 0.0f; pull.z = 0.0f;
            pull.radius = 10.0f;
            pull.entries = { 11318 };
            ai::NormalizePlanStep(pull);
            PlanStep after;
            after.kind = PlanStepKind::Move;
            after.x = 90.0f; after.y = 0.0f; after.z = 0.0f;
            pullPlan.steps = { pull, after };
            Run r = Start(&pullPlan);
            ScriptWorld w;
            w.Prepare(r);
            Mob walker;
            walker.handle = 5100; walker.entry = 999999;
            walker.x = 0.0f; walker.y = 0.0f; walker.z = 0.0f;
            walker.packSpawn = true;
            walker.spawnLoaded = false; walker.respawnPending = true;
            walker.walksPath = walksPath;
            w.mobs = { walker };
            Facts f;
            BuildFacts(f, w, r);
            fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = pullPlan.map;
            DungeonRun::MoveProbeCache probe;
            fx::ReadStepFacts(f, r, lead, probe, w);
            NoteChanged(f);
            Tick(r, f, kTickMs);
            std::pair<std::size_t, std::string> out{ r.step, r.note };
            return out;
        };
        std::pair<std::size_t, std::string> const plain = clear(false);
        std::pair<std::size_t, std::string> const walked = clear(true);
        std::string const want = "pack cleared; 999999 spawn 5100 did not hold: dead";
        if (plain.first != 1 || walked.first != 1 || plain.second != "pack cleared" || walked.second != want)
            failures.push_back("pack spawns: a dead pack walker did not hold, the cleared note names it and the row clears as "
                               "before (" + plain.second + " / " + walked.second + ")");
        else
            std::printf("pack spawns: a dead pack walker is named in the cleared note, the decision unchanged: ok\n");
    }
    // a wait_clear row guards the spawns its radius holds: a guard that walked 20 yd off its spawn (the row's
    // radius is 12) is still read, so the scan reaches past the radius and the row does not advance on a living pack
    {
        ai::DungeonPlan clearPlan;
        PlanStep wait;
        wait.kind = PlanStepKind::WaitClear;
        wait.x = 0.0f; wait.y = 0.0f; wait.z = 0.0f;
        wait.radius = 12.0f;
        wait.timeoutS = 30;
        clearPlan.steps = { wait };
        Run r = Start(&clearPlan);
        ScriptWorld w;
        w.Prepare(r);
        w.x = 0.0f; w.y = 0.0f; w.z = 0.0f;
        Mob guard;
        guard.handle = 6001; guard.entry = 6232;
        guard.x = 20.0f; guard.y = 0.0f; guard.z = 0.0f;
        guard.clearGuard = true; // its spawn is the row's own point; the creature walked 20 yd off it
        w.mobs = { guard };
        Facts f;
        fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = clearPlan.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        if (f.clearUnits.size() != 1 || f.clearUnits[0].entry != 6232 || w.clearRange <= 20.0f)
            failures.push_back("wait_clear: a guard that walked past the row's radius is still read by its spawn");
        else
            std::printf("wait_clear: an off-spawn guard is read past the radius: ok\n");
    }
    // a waypoint patroller guards nothing: the wider scan lists it while its walk is outside the radius (its spawn is
    // the row's point), and the read leaves it out, so the row clears as it did before the spawn binding
    {
        ai::DungeonPlan clearPlan;
        PlanStep wait;
        wait.kind = PlanStepKind::WaitClear;
        wait.x = 0.0f; wait.y = 0.0f; wait.z = 0.0f;
        wait.radius = 12.0f;
        wait.timeoutS = 30;
        clearPlan.steps = { wait };
        Run r = Start(&clearPlan);
        ScriptWorld w;
        w.Prepare(r);
        w.x = 0.0f; w.y = 0.0f; w.z = 0.0f;
        Mob patrol;
        patrol.handle = 6002; patrol.entry = 641;
        patrol.x = 40.0f; patrol.y = 0.0f; patrol.z = 0.0f;
        patrol.clearGuard = true; // its spawn is the row's own point; its walk has taken it 40 yd out
        patrol.ownWaypoint = true;
        w.mobs = { patrol };
        Facts f;
        fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = clearPlan.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        if (!f.clearUnits.empty() || WaitClearSpawnLeft(r, clearPlan.steps[0], f) != 0)
            failures.push_back("wait_clear: a waypoint patroller outside the radius guards the row by its spawn");
        else
            std::printf("wait_clear: a waypoint patroller outside the radius guards nothing: ok\n");
    }
    // a creature that only wanders at random stays around its spawn: chased 30 yd out of the radius, its spawn still
    // holds the row (the Gnomeregan wall's 6232 is such a spawn)
    {
        ai::DungeonPlan clearPlan;
        PlanStep wait;
        wait.kind = PlanStepKind::WaitClear;
        wait.x = 0.0f; wait.y = 0.0f; wait.z = 0.0f;
        wait.radius = 12.0f;
        wait.timeoutS = 30;
        clearPlan.steps = { wait };
        Run r = Start(&clearPlan);
        ScriptWorld w;
        w.Prepare(r);
        w.x = 0.0f; w.y = 0.0f; w.z = 0.0f;
        Mob guard;
        guard.handle = 6003; guard.entry = 6232;
        guard.x = 30.0f; guard.y = 0.0f; guard.z = 0.0f;
        guard.clearGuard = true; // its spawn is the row's own point; a chase took it 30 yd out
        // neither fact set: random (or idle) movement, no waypoint leader
        w.mobs = { guard };
        Facts f;
        fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = clearPlan.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        if (f.clearUnits.size() != 1 || f.clearUnits[0].entry != 6232 ||
            WaitClearSpawnLeft(r, clearPlan.steps[0], f) != 1)
            failures.push_back("wait_clear: a random-movement guard outside the radius loses its spawn");
        else
            std::printf("wait_clear: a random-movement guard keeps its spawn: ok\n");
    }
    // wait_clear binds to spawn ids (the Gnomeregan wall's 6232, 12-05): the host's creature scan reads it as a follower of a
    // waypoint leader (ObserveCreature: GetFormation()->GetLeader() on WAYPOINT, filled by ClearHostiles), 20 yd off the
    // spawn that is the row's point, so the scan drops it (roams) and the row used to clear with the pack alive. The spawn
    // lookup (CoreStepWorld::WaitClearSpawns: the spawn index's spawns inside the radius, GetCreatureBySpawnId) says alive,
    // so the row holds and pauses at its timeout naming 6232 and spawn 20030255. On 77a6583f9 the scan-only rule reads 0
    // here (asserted below), so the row advanced at the first tick.
    {
        ai::DungeonPlan clearPlan;
        PlanStep wait;
        wait.kind = PlanStepKind::WaitClear;
        wait.x = 0.0f; wait.y = 0.0f; wait.z = 0.0f;
        wait.radius = 12.0f;
        wait.timeoutS = 30;
        PlanStep after;
        after.kind = PlanStepKind::Move;
        after.x = 90.0f; after.y = 0.0f; after.z = 0.0f;
        clearPlan.steps = { wait, after };
        Run r = Start(&clearPlan);
        ScriptWorld w;
        w.Prepare(r);
        Mob guard;
        guard.handle = 6004; guard.entry = 6232;
        guard.x = 20.0f; guard.y = 0.0f; guard.z = 0.0f;
        guard.clearGuard = true;             // ClearHostiles lists it with its spawn at the row's point
        guard.followsWaypointLeader = true;  // the host's formation read: roams, so the scan's spawn binding drops it
        guard.waitSpawnId = 20030255;
        w.mobs = { guard };
        bool oldRuleCleared = false, heldWhole = true, paused = false;
        std::string pauseNote;
        for (int tick = 0; tick < 40 && !paused && r.step == 0; ++tick)
        {
            w.Prepare(r);
            Facts f;
            BuildFacts(f, w, r);
            fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = clearPlan.map;
            DungeonRun::MoveProbeCache probe;
            fx::ReadStepFacts(f, r, lead, probe, w);
            NoteChanged(f);
            // the scan-only rule of 77a6583f9: neither a creature near the point nor a scan-bound spawn
            std::uint32_t scanOnly = WaitClearCount(clearPlan.steps[0], f);
            for (HostileSpot const& h : f.clearUnits)
                if (WaitClearSpotIsSpawnBound(clearPlan.steps[0], h))
                    ++scanOnly;
            oldRuleCleared = oldRuleCleared || scanOnly == 0;
            Tick(r, f, kTickMs);
            heldWhole = heldWhole && (r.step == 0 || r.state == State::Paused);
            if (r.state == State::Paused)
            {
                paused = true;
                pauseNote = r.note;
            }
        }
        bool const named = pauseNote.find("6232") != std::string::npos && pauseNote.find("20030255") != std::string::npos;
        if (!oldRuleCleared || !heldWhole || r.step != 0 || !paused || !named)
            failures.push_back("wait_clear: a guard spawn alive by its spawn id holds the row and the pause names 6232 / spawn 20030255 (note: " + pauseNote + ")");
        else
            std::printf("wait_clear: a follower of a waypoint leader off its spawn holds by spawn id and pauses naming it: ok\n");
    }
    // the same row once the spawn is read dead: it clears, so the hold ends with the creature
    {
        ai::DungeonPlan clearPlan;
        PlanStep wait;
        wait.kind = PlanStepKind::WaitClear;
        wait.x = 0.0f; wait.y = 0.0f; wait.z = 0.0f;
        wait.radius = 12.0f;
        wait.timeoutS = 30;
        PlanStep after;
        after.kind = PlanStepKind::Move;
        after.x = 90.0f; after.y = 0.0f; after.z = 0.0f;
        clearPlan.steps = { wait, after };
        Run r = Start(&clearPlan);
        ScriptWorld w;
        w.Prepare(r);
        Mob guard;
        guard.handle = 6005; guard.entry = 6232;
        guard.x = 20.0f; guard.y = 0.0f; guard.z = 0.0f;
        guard.alive = false;
        guard.clearGuard = true;
        guard.followsWaypointLeader = true;
        guard.waitSpawnId = 20030255;
        w.mobs = { guard };
        Facts f;
        BuildFacts(f, w, r);
        fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = clearPlan.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        Tick(r, f, kTickMs);
        if (r.step != 1 || r.state != State::Running)
            failures.push_back("wait_clear: a guard spawn read dead clears the row");
        else
            std::printf("wait_clear: a dead guard spawn clears the row: ok\n");
    }
    // a fleeing unit of the step's own entry (ObserveCreature fills fleeing and the health percent) 30 yd from the point
    // with its spawn inside the radius is the row's pack running (gate off: the 40 yd row ring), residue the hold pulls
    // again; on 77a6583f9 the fleeing flag made it Left.
    {
        ai::DungeonPlan plan2;
        PlanStep pull;
        pull.kind = PlanStepKind::Pull;
        pull.x = 0.0f; pull.y = 0.0f; pull.z = 0.0f;
        pull.radius = 13.7f;
        pull.entries = { 6212, 6234 };
        plan2.steps = { pull };
        Run r = Start(&plan2);
        ScriptWorld w;
        w.Prepare(r);
        Mob runner;
        runner.handle = 7001; runner.entry = 6234;
        runner.x = 30.0f; runner.y = 0.0f; runner.z = 0.0f;
        runner.fleeing = true; runner.healthPct = 9.0f; runner.homeAtStep = true;
        w.mobs = { runner };
        Facts f;
        fx::LeadView lead; lead.x = 0.0f; lead.y = 0.0f; lead.z = 0.0f; lead.alive = true; lead.mapId = plan2.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        NoteChanged(f);
        if (f.packResidue.size() != 1 || f.packResidue[0].guid != 7001 || !f.packResidue[0].spawnOwned)
            failures.push_back("a fleeing unit of the step's entry whose spawn is in the radius, 30 yd out, is residue");
        else
            std::printf("a fleeing unit of the step's own entry within 40 yd is residue, not Left: ok\n");
    }
    // the lead floor and the lead's facts
    {
        Facts f;
        fx::LeadObs lo;
        lo.alive = true; lo.z = 100.0f; lo.ground.mmapLoaded = true; lo.ground.mapFloorZ = 70.0f;
        lo.casting = true; lo.inWater = false; lo.moveFailed = true; lo.moveFailReason = "no path";
        fx::ReadLeadFacts(f, lo);
        NoteChanged(f);
        if (!f.leadOffFloor || !f.leadCasting || !f.leadMoveFailed)
            failures.push_back("lead facts (off floor, casting, move failed)");
        fx::LeadObs ok2; ok2.z = 71.0f; ok2.ground.mmapLoaded = true; ok2.ground.mapFloorZ = 70.0f;
        Facts g;
        fx::ReadLeadFacts(g, ok2);
        if (g.leadOffFloor)
            failures.push_back("a lead 1 yd over the floor must not read off the floor");
        fx::LeadObs nomesh; nomesh.z = 100.0f; nomesh.ground.mapFloorZ = 70.0f;
        Facts h;
        fx::ReadLeadFacts(h, nomesh);
        if (h.leadOffFloor)
            failures.push_back("with no navmesh the floor cannot be judged: leadOffFloor stays false");
    }
    // a real player in the group (Facts::players) is the core reader's; the roll-up of a bot party with a member in combat and a mana user
    {
        Facts f;
        std::vector<fx::PartyEntry> party(2);
        party[0].name = "T"; party[0].present = true; party[0].alive = true; party[0].isLead = true; party[0].inCombat = true; party[0].usesMana = true; party[0].manaPct = 40; party[0].eating = true;
        party[1].name = "P"; party[1].present = true; party[1].alive = true; party[1].healer = true; party[1].usesMana = true; party[1].manaPct = 70; party[1].healthPct = 60; party[1].canResurrect = true; party[1].dps = false;
        fx::RollUpParty(f, party);
        if (!(f.anyInCombat && f.leadInCombat && f.minManaPct == 40 && f.minHealerManaPct == 70 && f.minHealthPct == 60 && f.rezzer && f.eating == 1))
            failures.push_back("party roll-up");
    }
    // A critter (or a one-hp ambient creature) is never an engaged unit, and a combat flag it holds alone is no fight:
    // the read hands the policy no combat, so a finished pull's fight ends instead of running the ceiling to a pause.
    {
        fx::EngagedObs rat;
        rat.handle = 0xF13000083E00763Dull;
        rat.entry = 2110;
        rat.creature = true;
        rat.creatureType = kCreatureCritter;
        rat.health = rat.maxHealth = 1;
        rat.partyHits = true;
        rat.hitsParty = true;
        Facts f;
        f.anyInCombat = true;
        f.leadInCombat = true;
        f.members.resize(1);
        f.members[0].name = "Mtank";
        f.members[0].inCombat = true;
        std::size_t cut = 0;
        fx::ReadFightFacts(f, nullptr, { rat }, nullptr, &cut, true, true);
        bool ok = cut == 0 && f.engagedRead && f.engagedUnits.empty() && !f.anyInCombat && !f.leadInCombat &&
            !f.staleCombat && !f.members[0].inCombat;
        // A real unit beside it is the fight, and only it is engaged.
        fx::EngagedObs mob = rat;
        mob.handle = 0xF130000F0F000001ull;
        mob.entry = 3853;
        mob.creatureType = kCreatureHumanoid;
        mob.health = mob.maxHealth = 100;
        Facts g;
        g.anyInCombat = true;
        g.leadInCombat = true;
        fx::ReadFightFacts(g, nullptr, { rat, mob }, nullptr, &cut, true, false);
        ok = ok && g.anyInCombat && g.leadInCombat && g.engagedUnits.size() == 1 && g.engagedUnits[0].entry == 3853;
        // One hp is ambient whatever its creature type.
        fx::EngagedObs beetle = rat;
        beetle.creatureType = kCreatureBeast;
        Facts h;
        h.anyInCombat = true;
        fx::ReadFightFacts(h, nullptr, { beetle }, nullptr, &cut, true, true);
        ok = ok && h.engagedUnits.empty() && !h.anyInCombat;
        // The decision over the bots' partner reads: any in-combat bot with an unread or real partner keeps the fight.
        fx::CombatPartners in, out, unread, real;
        in.inCombat = true; in.read = true;
        out.inCombat = false;
        unread.inCombat = true; unread.read = false;
        real.inCombat = true; real.read = true; real.allAmbient = false;
        ok = ok && fx::CritterOnlyCombat({ in }) && fx::CritterOnlyCombat({ out, in }) &&
            !fx::CritterOnlyCombat({ in, unread }) && !fx::CritterOnlyCombat({ in, real }) && !fx::CritterOnlyCombat({ out });
        if (!ok)
            failures.push_back("a critter is never an engaged unit and its combat alone is no fight");
        else
            std::printf("critter engaged read: excluded, its combat alone is no fight: ok\n");
    }
    // The stalled-fight release reads the core's own "cannot reach" (UnitFact::cannotReach): the engaged read carries it.
    {
        fx::EngagedObs fish;
        fish.handle = 0xF130000001000019ull;
        fish.entry = 4827;
        fish.creature = true;
        fish.creatureType = kCreatureHumanoid;
        fish.health = fish.maxHealth = 100;
        fish.cannotReach = true;
        Facts f;
        f.anyInCombat = true;
        f.leadInCombat = true;
        std::size_t cut = 0;
        fx::ReadFightFacts(f, nullptr, { fish }, nullptr, &cut, true, false);
        if (!(cut == 0 && f.engagedRead && f.engagedUnits.size() == 1 && f.engagedUnits[0].cannotReach))
            failures.push_back("the engaged read copies cannotReach");
        else
            std::printf("engaged read: cannotReach copied: ok\n");
    }
    {
        // TBF #977: a phase-counter data hold with entries (Zul'Farrak's pyramid waves, radius 14) reads its units out to 50 yd;
        // the same row without the at-least flag, and a smaller radius row of another kind, keep the radius.
        ai::PlanStep step;
        step.kind = ai::PlanStepKind::Hold;
        step.entry = 1;
        step.param = 7;
        step.flags = ai::kPlanFlagDoneData | ai::kPlanFlagDoneDataAtLeast;
        step.x = 1887.0f;
        step.y = 1284.0f;
        step.z = 43.7f;
        step.radius = 14.0f;
        step.entries = { 7787, 7788 };
        fx::CreatureObs near, mid, far, dead;
        near.handle = 1; near.entry = 7787; near.x = 1887.0f; near.y = 1274.0f; near.z = 42.0f;
        mid.handle = 2; mid.entry = 7788; mid.x = 1887.0f; mid.y = 1264.0f; mid.z = 41.5f;   // 20 yd: the landing's far end
        far.handle = 3; far.entry = 7787; far.x = 1887.0f; far.y = 1246.0f; far.z = 28.0f;   // on the ramp, 38 yd off
        dead.handle = 4; dead.entry = 7787; dead.alive = false; dead.x = 1887.0f; dead.y = 1266.0f; dead.z = 41.5f;
        fx::CreatureObs base;
        base.handle = 5; base.entry = 7788; base.x = 1887.0f; base.y = 1205.0f; base.z = 9.0f;   // at the stairs' foot, beyond 50 yd
        Facts f;
        fx::ReadHoldUnits(f, step, { near, mid, far, dead, base });
        bool ok = f.units.size() == 3 && f.eventDown == 1;
        ai::PlanStep exact = step;
        exact.flags = ai::kPlanFlagDoneData;
        Facts g;
        fx::ReadHoldUnits(g, exact, { near, mid, far, dead, base });
        ok = ok && g.units.size() == 1 && g.eventDown == 0;
        if (!ok)
            failures.push_back("a phase-counter data hold reads its units out to 50 yd, an exact one keeps its radius");
        else
            std::printf("hold read radius: at-least data holds read 50 yd, others their radius: ok\n");
    }
    {
        // TBF #1055: a crew-guard hold (Zul'Farrak's pyramid, key NPC Weegli 7607). The glue's unit read keeps whom a unit is on and where
        // that friendly creature stands; the key NPC is searched on every step from the hold to his gossip row (alive, a corpse, nobody).
        ai::PlanStep hold;
        hold.kind = ai::PlanStepKind::Hold;
        hold.entry = 1;
        hold.param = 7;
        hold.flags = ai::kPlanFlagDoneData | ai::kPlanFlagDoneDataAtLeast | ai::kPlanFlagCrewGuard;
        hold.item = 7607;
        hold.x = 1887.0f; hold.y = 1284.0f; hold.z = 43.7f;
        hold.radius = 14.0f;
        hold.entries = { 7787 };
        fx::CreatureObs onCrew, loose;
        onCrew.handle = 1; onCrew.entry = 7787; onCrew.x = 1887.0f; onCrew.y = 1270.0f; onCrew.z = 42.0f;
        onCrew.victimCrew = true; onCrew.crewX = 1884.0f; onCrew.crewY = 1264.0f; onCrew.crewZ = 41.5f;
        loose.handle = 2; loose.entry = 7787; loose.x = 1887.0f; loose.y = 1275.0f; loose.z = 42.0f;
        Facts f;
        f.keyNpcGuid = 77;
        onCrew.victim = 77;
        fx::ReadHoldUnits(f, hold, { onCrew, loose });
        bool ok = f.units.size() == 2 && f.units[0].victimCrew && f.units[0].crewX == 1884.0f && f.units[0].crewY == 1264.0f &&
            !f.units[1].victimCrew && f.units[0].victimKey && !f.units[1].victimKey;
        // An exact-data hold (radius 14, no sweep read) keeps a unit on the crew outside its radius, by the guard's own reach, and drops a loose one.
        ai::PlanStep exact = hold;
        exact.flags = ai::kPlanFlagDoneData | ai::kPlanFlagCrewGuard;
        fx::CreatureObs outside, outsideLoose;
        outside.handle = 3; outside.entry = 7787; outside.x = 1887.0f; outside.y = 1290.0f + 14.0f; outside.z = 43.7f;
        outside.victimCrew = true; outside.crewX = 1887.0f; outside.crewY = 1284.0f + 14.0f + 3.0f; outside.crewZ = 43.7f;
        outsideLoose = outside; outsideLoose.handle = 4; outsideLoose.victimCrew = false; outsideLoose.y = 1314.0f; // 30 yd: beyond the crew-guard read (radius + 10 = 24)
        fx::CreatureObs farCrew = outside; farCrew.handle = 6; farCrew.y = 1314.0f; // on the crew but past the read: never listed (not down the ramp)
        Facts g;
        fx::ReadHoldUnits(g, exact, { outside, outsideLoose, farCrew });
        ok = ok && g.units.size() == 1 && g.units[0].victimCrew;
        // A crowded wave (more units than the list holds) does not crowd out the unit on the key NPC, listed after them.
        std::vector<fx::CreatureObs> crowd;
        for (std::size_t i = 0; i < fx::kMaxListed + 5; ++i)
        {
            fx::CreatureObs c;
            c.handle = 1000 + i; c.entry = 7787; c.x = 1887.0f; c.y = 1280.0f; c.z = 43.7f;
            crowd.push_back(c);
        }
        fx::CreatureObs late = outside;
        late.handle = 5000;
        late.victim = 77;
        crowd.push_back(late);
        Facts h;
        h.keyNpcGuid = 77;
        fx::ReadHoldUnits(h, hold, crowd);
        bool seenLate = false;
        for (UnitFact const& u : h.units)
            seenLate = seenLate || (u.guid == 5000 && u.victimKey);
        ok = ok && seenLate && h.units.size() == fx::kMaxListed;
        ai::PlanStep gossip;
        gossip.kind = ai::PlanStepKind::Gossip;
        gossip.entry = 7607;
        gossip.param = 1;
        gossip.x = 1880.0f; gossip.y = 1200.0f; gossip.z = 9.0f;
        gossip.timeoutS = 90;
        ai::NormalizePlanStep(gossip);
        ai::PlanStep walk;
        walk.kind = ai::PlanStepKind::Move;
        walk.x = 1885.0f; walk.y = 1250.0f; walk.z = 41.0f;
        ai::NormalizePlanStep(walk);
        ai::NormalizePlanStep(hold);
        ai::DungeonPlan plan;
        plan.steps = { walk, hold, walk, gossip };
        struct KeyWorld : fx::StepWorld
        {
            std::vector<fx::CreatureObs> found;
            fx::PathObs PathFromLead(float, float, float) override { return fx::PathObs(); }
            bool LeadSees(float, float, float) override { return true; }
            std::vector<fx::CreatureObs> CreaturesOfEntry(std::uint32_t entry, float) override
            {
                std::vector<fx::CreatureObs> out;
                for (fx::CreatureObs const& c : found)
                    if (c.entry == entry)
                        out.push_back(c);
                return out;
            }
            bool OwnBoss(ai::PlanStep const&, fx::OwnBossObs&) override { return false; }
            bool BossSpawns(ai::PlanStep const&, std::vector<fx::BossSpawnObs>&) override { return false; }
            void HopCandidates(float, float, float, float, std::vector<fx::HopObs>&) override {}
            bool GroundUnder(fx::CreatureObs const&, float, float&) override { return false; }
            void HostilesNear(float, std::vector<fx::ForwardObs>&) override {}
            std::string EntryName(std::uint32_t entry) override { return entry == 7607 ? "Weegli Blastfuse" : std::string(); }
        } w;
        fx::CreatureObs weegli;
        weegli.handle = 9; weegli.entry = 7607; weegli.alive = true;
        w.found = { weegli };
        Run run = Start(&plan, 1);
        fx::LeadView lead;
        lead.x = 1887.0f; lead.y = 1260.0f; lead.z = 42.0f;
        lead.mapId = plan.map;
        Facts alive;
        fx::ReadKeyNpc(alive, run, w, lead);
        ok = ok && alive.keyNpcRead && alive.keyNpcAlive && !alive.keyNpcCorpse;
        ok = ok && alive.keyNpcGuid == 9;
        weegli.alive = false;
        w.found = { weegli };
        // A corpse of a creature the run never saw alive is no proof; the one it saw alive is (a stale corpse of the entry is none).
        Facts stale;
        fx::ReadKeyNpc(stale, run, w, lead);
        ok = ok && stale.keyNpcRead && !stale.keyNpcAlive && !stale.keyNpcCorpse;
        run.keyNpcGuid = 9;
        Facts dead;
        fx::ReadKeyNpc(dead, run, w, lead);
        ok = ok && dead.keyNpcRead && !dead.keyNpcAlive && dead.keyNpcCorpse && dead.keyNpcName == "Weegli Blastfuse";
        run.keyNpcGuid = 8;
        Facts other;
        fx::ReadKeyNpc(other, run, w, lead);
        ok = ok && !other.keyNpcCorpse;
        run.keyNpcGuid = 0;
        w.found.clear();
        Facts gone;
        fx::ReadKeyNpc(gone, run, w, lead);
        ok = ok && gone.keyNpcRead && !gone.keyNpcAlive && !gone.keyNpcCorpse;
        // A dead lead, one on another map (the released ghost outside the instance) and one far from the spot read nobody: a wipe must not
        // read a living Weegli as gone.
        w.found = { weegli };
        weegli.alive = true;
        w.found = { weegli };
        fx::LeadView ghost = lead; ghost.alive = false;
        fx::LeadView otherMap = lead; otherMap.mapId = plan.map + 1;
        fx::LeadView far = lead; far.x += 400.0f;
        for (fx::LeadView const& l : { ghost, otherMap, far })
        {
            Facts unread;
            fx::ReadKeyNpc(unread, run, w, l);
            ok = ok && !unread.keyNpcRead && !unread.keyNpcAlive;
        }
        w.found.clear();
        // Before the hold (step 0) and on the gossip row itself nobody is searched for.
        Run before = Start(&plan, 0);
        Facts none;
        fx::ReadKeyNpc(none, before, w, lead);
        Run atGossip = Start(&plan, 3);
        Facts none2;
        fx::ReadKeyNpc(none2, atGossip, w, lead);
        ok = ok && !none.keyNpcRead && !none2.keyNpcRead;
        if (!ok)
            failures.push_back("#1055: a crew-guard hold's units carry whom they are on, and the key NPC is read from the hold to his gossip row");
        else
            std::printf("crew guard read: victim crew kept, key NPC alive/corpse/gone, only between the hold and his gossip: ok\n");
    }
}

// #942: Facts::leadShotYd. The glue reads PullStrategy::GetRangedOpeningRange (a bow tank: Shoot Bow's 35 yd less the
// contact distance; no ranged weapon, skill, spell or ammo: 0) and keeps it on an authored stand-pull step
// (AuthoredStandStep, the same rule the glue calls) and on a wait_clear step (its returning-walker pull, #1043: the
// glue passes true there too); every other row reads 0. A stand request reads as none found.
// #1016: the lead's pull strategy state reaches Facts with the guard read (and only then).
void LeadPullChecks(std::vector<std::string>& failures)
{
    fx::LeadObs lo;
    lo.guardRead = true;
    lo.pullRead = true;
    lo.pullActive = true;
    Facts f;
    fx::ReadLeadFacts(f, lo);
    bool ok = f.leadPullRead && f.leadPullActive;
    lo.pullActive = false;
    Facts g;
    fx::ReadLeadFacts(g, lo);
    ok = ok && g.leadPullRead && !g.leadPullActive;
    fx::LeadObs quiet; // no guard read: the pull strategy was not asked
    Facts h;
    fx::ReadLeadFacts(h, quiet);
    ok = ok && !h.leadPullRead && !h.leadPullActive;
    if (!ok)
        failures.push_back("#1016: the lead's pull strategy state must reach Facts::leadPullRead / leadPullActive with the guard read");
}

void StandShotChecks(std::vector<std::string>& failures)
{
    std::size_t const before = failures.size();
    ai::DungeonPlan plan;
    ai::PlanStep stand;
    stand.kind = ai::PlanStepKind::Move;
    stand.x = -12250.0f;
    stand.y = -1497.5f;
    stand.z = 132.8f;
    stand.leg = 0;
    ai::NormalizePlanStep(stand);
    ai::PlanStep standPull;
    standPull.kind = ai::PlanStepKind::Pull;
    standPull.x = -12259.0f;
    standPull.y = -1487.0f;
    standPull.z = 130.9f;
    standPull.entries = {11368, 14750};
    standPull.radius = 4.0f;
    standPull.flags = ai::kPlanFlagStandPull;
    standPull.leg = 0;
    ai::NormalizePlanStep(standPull);
    ai::PlanStep plainPull = standPull;
    plainPull.flags = 0;
    ai::NormalizePlanStep(plainPull);
    plan.steps = {stand, standPull, stand, plainPull};
    float const bow = 35.0f - 1.5f; // Shoot Bow's max range less CONTACT_DISTANCE (PullStrategy::GetRange's read)
    Run onStand = Start(&plan, 1);
    Run onPlain = Start(&plan, 3);
    float const ranged = fx::LeadShotYd(AuthoredStandStep(onStand), bow);
    float const noWeapon = fx::LeadShotYd(AuthoredStandStep(onStand), 0.0f);
    float const plain = fx::LeadShotYd(AuthoredStandStep(onPlain), bow);
    float const judgement = fx::LeadShotYd(AuthoredStandStep(onStand), 10.0f - 1.5f);
    if (!AuthoredStandStep(onStand) || AuthoredStandStep(onPlain))
        failures.push_back("#942: AuthoredStandStep must hold on the flag-8192 row only");
    if (ranged != bow)
        failures.push_back("#942: a bow tank on a stand-pull row must read its shot range, got " + std::to_string(ranged));
    if (noWeapon != 0.0f)
        failures.push_back("#942: a tank with no ranged pull must read 0");
    if (plain != 0.0f)
        failures.push_back("#942: a plain pull row must read 0 (the pull stand rules stay off there)");
    if (judgement != 0.0f)
        failures.push_back("#942: a melee-range opener (Judgement) must read 0");
    Facts f;
    f.leadShotYd = ranged;
    fx::AnswerShotStandUnread(f, 9);
    bool const answered = f.shotStandGuid == 9 && !f.shotStandKnown && !f.shotStandBlocked;
    Facts none;
    fx::AnswerShotStandUnread(none, 9);
    Facts unasked;
    unasked.leadShotYd = ranged;
    fx::AnswerShotStandUnread(unasked, 0);
    if (!answered || none.shotStandGuid != 0 || unasked.shotStandGuid != 0)
        failures.push_back("#942: a stand request with a shot must read as read and not found; none without one");
    if (failures.size() == before)
        std::printf("stand-pull shot read (#942): bow %.1f yd on the stand-pull row, 0 without a ranged pull, 0 on a plain row, "
                    "0 for Judgement, stand request answered as none found: ok\n", ranged);
}

// #942 r2: the stand pull's unit reads (fx::FillStandPullUnits: UnitFact::losLead and ::patrols) through the REAL
// policy, with ForeverCore's keys (pullStand, standClearance, standDiscipline all off; standPatrols filled since #943) and the shot the
// glue reads (a 30 yd bow). `fill` false is the b96b006d8 glue: leadShotYd set, every unit at its UnitFact defaults.
void StandPullFillChecks(std::vector<std::string>& failures)
{
    std::size_t const before = failures.size();
    struct Seen { bool patrols; bool los; std::uint32_t cycleMs = 0; };
    std::map<std::uint64_t, Seen> world;
    std::size_t asked = 0;
    // #1057: where the scripted world's first point with a line of sight lies (set per plan below, a few yards off its stand).
    float offX = 0.0f, offY = 0.0f, offZ = 0.0f;
    auto read = [&world, &offX, &offY, &offZ](std::uint64_t handle, bool wantLos, fx::StandPullUnitObs& o)
    {
        auto const it = world.find(handle);
        if (it == world.end())
            return;
        o.read = true;
        o.ownWaypoint = it->second.patrols;
        o.los = wantLos && it->second.los;
        o.losStandRead = wantLos; // #1016: the stand's own sight, asked with the tank's
        o.losStand = wantLos && it->second.los;
        o.cycleMs = it->second.cycleMs;
        // #1057: the point the tank steps off the stand to, looked for when the stand cannot see the unit.
        o.stepOffRead = o.losStandRead && !o.losStand;
        o.stepOffKnown = o.stepOffRead;
        o.stepOffX = offX;
        o.stepOffY = offY;
        o.stepOffZ = offZ;
    };
    auto facts = [&](float leadX, float leadY, float leadZ, std::uint32_t entry, float dist, float unitZ, bool fill)
    {
        Facts f;
        f.total = 5;
        f.alive = 5;
        f.carrier = "Tanky";
        f.seen = true;
        f.holdUnitsRead = true;
        f.leadX = leadX;
        f.leadY = leadY;
        f.leadZ = leadZ;
        f.leadShotYd = fx::LeadShotYd(true, 30.0f);
        UnitFact u;
        u.guid = 9;
        u.entry = entry;
        u.distLead = dist;
        u.hostile = true;
        u.z = unitZ;
        f.units = {u};
        if (fill)
            asked += fx::FillStandPullUnits(f, read);
        return f;
    };
    // The pull row (ZG's Bat Rider pack): radius 4, its stand the move row right before it.
    ai::DungeonPlan pullPlan;
    pullPlan.killFirst = {14750};
    ai::PlanStep stand;
    stand.kind = ai::PlanStepKind::Move;
    stand.x = -12250.0f;
    stand.y = -1497.5f;
    stand.z = 132.8f;
    stand.leg = 0;
    ai::NormalizePlanStep(stand);
    ai::PlanStep pull;
    pull.kind = ai::PlanStepKind::Pull;
    pull.x = -12259.0f;
    pull.y = -1487.0f;
    pull.z = 130.9f;
    pull.entries = {11368, 14750};
    pull.radius = 4.0f;
    pull.flags = ai::kPlanFlagStandPull;
    pull.leg = 0;
    ai::NormalizePlanStep(pull);
    ai::PlanStep after = stand;
    after.leg = 1;
    pullPlan.steps = {stand, pull, after};
    auto pullFacts = [&](float dist, bool fill) { return facts(stand.x, stand.y, stand.z, 14750, dist, pull.z, fill); };
    offX = stand.x + 6.0f; // the tank's few steps off the stand for its sight
    offY = stand.y;
    offZ = stand.z;

    // 1. A patroller out of shot: the row holds at the stand; in shot with sight it fires from the stand.
    world = {{9, Seen{true, true}}};
    {
        Run r = Start(&pullPlan, 1);
        Facts f = pullFacts(60.0f, true);
        bool const filled = f.units.front().patrols && !f.units.front().losLead && !f.units.front().losStandKnown; // out of shot: no sight asked (#1016: the stand's not known either)
        std::string const wait = Tick(r, f, kTickMs);
        bool const held = wait.empty() && r.state == State::Running && r.step == 1 &&
            r.note.find("waiting at the stand for 14750") != std::string::npos;
        std::string const waitNote = r.note;
        Facts in = pullFacts(27.0f, true);
        std::string const shot = Tick(r, in, kTickMs);
        if (!filled || !held || shot != "pullback 9" || !in.units.front().losLead || !in.units.front().losStandKnown || !in.units.front().losStand)
            failures.push_back("#942 r2: a patroller must hold the stand-pull row out of shot and fire in shot with sight; got '" +
                wait + "' (" + waitNote + ") then '" + shot + "' (" + r.note + ")");
        Run old = Start(&pullPlan, 1);
        Facts o = pullFacts(60.0f, false);
        Tick(old, o, kTickMs);
        if (old.note.find("not waiting for units that walk no patrol") == std::string::npos)
            failures.push_back("#942 r2: the unfilled read must judge the patroller static (the b96b006d8 symptom): " + old.note);
    }
    // 1b. #1016: the read's nearest unit left (the away-patrol re-pull's unit) gets the stand's sight too, by its distance from the lead bot.
    world = {{9, Seen{true, false}}, {77, Seen{false, false}}};
    {
        Facts f = pullFacts(60.0f, false);
        f.packNearestLeft.guid = 77;
        f.packNearestLeft.entry = 14750;
        f.packNearestLeft.x = f.leadX + 15.0f;
        f.packNearestLeft.y = f.leadY;
        f.packNearestLeft.z = f.leadZ;
        fx::FillStandPullUnits(f, read);
        Facts far = pullFacts(60.0f, false);
        far.packNearestLeft.guid = 77;
        far.packNearestLeft.x = far.leadX + 60.0f;
        far.packNearestLeft.y = far.leadY;
        far.packNearestLeft.z = far.leadZ;
        fx::FillStandPullUnits(far, read);
        if (!f.packNearestLeft.losStandKnown || f.packNearestLeft.losStand || f.packNearestLeft.losLead || far.packNearestLeft.losStandKnown)
            failures.push_back("#1016: the nearest unit left must be asked for the stand's sight within the shot only (and no tank sight)");
    }
    // 1c. #1057: the step-off point is set only when the stand cannot see the unit (an in-sight one keeps it unset: the tank opens
    // from the stand), the point the run's clearance is read from as well.
    world = {{9, Seen{false, false}}};
    Facts blocked = pullFacts(20.0f, true);
    world = {{9, Seen{false, true}}};
    Facts inSight = pullFacts(20.0f, true);
    if (!blocked.units.front().losStandKnown || blocked.units.front().losStand || !blocked.units.front().stepOffKnown ||
        blocked.units.front().stepOffX != offX || blocked.units.front().stepOffY != offY || blocked.units.front().stepOffZ != offZ)
        failures.push_back("#1057: the step-off point must be filled when the stand cannot see the unit");
    if (!inSight.units.front().losStand || inSight.units.front().stepOffKnown)
        failures.push_back("#1057: an in-sight unit must keep the step-off point unset");

    // 2. A static unit in shot with sight: fires at once (the unfilled read names it static first).
    world = {{9, Seen{false, true}}};
    {
        Run r = Start(&pullPlan, 1);
        Facts f = pullFacts(20.0f, true);
        std::string const order = Tick(r, f, kTickMs);
        if (order != "pullback 9")
            failures.push_back("#942 r2: a static unit in shot and sight must be pulled from the stand at once; got '" + order +
                "' (" + r.note + ")");
    }
    // 3. No sight: a static unit falls back to the plain pull after the one-tick note, and the plain pull's way to the sight is the
    // run's own walk to the step-off point (the pull order alone would walk the tank at the unit); the pull goes out once the tank's
    // own sight holds from there. A patroller in range is not waited for either (#1057): the gate starts the same walk at once.
    world = {{9, Seen{false, false}}};
    {
        Run r = Start(&pullPlan, 1);
        Facts f = pullFacts(20.0f, true);
        std::string const first = Tick(r, f, kTickMs);
        bool const noted = first.empty() && r.note.find("not waiting for units that walk no patrol") != std::string::npos;
        std::string order;
        for (int i = 0; i < 4 && order.empty(); ++i)
            order = Tick(r, f, kTickMs);
        bool const walk = order == "move -12244.0 -1497.5 132.8"; // offX/offY/offZ: the few steps off the stand
        Facts at = facts(offX, offY, offZ, 14750, 20.0f, pull.z, true);
        at.units.front().losLead = true; // the glue's read from the point: the tank sees it there
        std::string const shot = Tick(r, at, kTickMs);
        if (!noted || !walk || shot != "pullback 9")
            failures.push_back("#942 r2: a static unit out of sight must fall back to the plain pull from its step-off point; got '" +
                first + "' then '" + order + "' then '" + shot + "' (" + r.note + ")");
    }
    world = {{9, Seen{true, false}}};
    {
        Run r = Start(&pullPlan, 1);
        Facts f = pullFacts(20.0f, true);
        std::string walk;
        for (int i = 0; i < 4 && walk.empty() && r.state == State::Running; ++i)
            walk = Tick(r, f, kTickMs);
        Facts at = facts(offX, offY, offZ, 14750, 20.0f, pull.z, true);
        at.units.front().losLead = true; // the glue's read from the point: the tank sees it there
        std::string const shot = Tick(r, at, kTickMs);
        if (walk != "move -12244.0 -1497.5 132.8" || shot != "pullback 9")
            failures.push_back("#1057: a patroller in range but out of sight must walk the tank to its step-off point and fire from it; "
                "got '" + walk + "' then '" + shot + "' (" + r.note + ")");
    }
    // 4. A boss stand-pull row: holds out of shot, fires in shot with sight. Unfilled, he is never in sight and the row
    // waits (600 s, then the pause).
    ai::DungeonPlan bossPlan;
    ai::PlanStep bossStand;
    bossStand.kind = ai::PlanStepKind::Move;
    bossStand.x = -5842.0f;
    bossStand.y = -3807.0f;
    bossStand.z = 200.7f;
    bossStand.leg = 0;
    ai::NormalizePlanStep(bossStand);
    ai::PlanStep boss;
    boss.kind = ai::PlanStepKind::Boss;
    boss.x = -5820.0f;
    boss.y = -3797.19f;
    boss.z = 201.241f;
    boss.entry = 3976;
    boss.radius = 95.0f;
    boss.flags = ai::kPlanFlagStandPull;
    boss.leg = 0;
    ai::NormalizePlanStep(boss);
    ai::PlanStep bossAfter = bossStand;
    bossAfter.leg = 1;
    bossPlan.steps = {bossStand, boss, bossAfter};
    auto bossFacts = [&](float dist, bool fill) { return facts(bossStand.x, bossStand.y, bossStand.z, 3976, dist, boss.z, fill); };
    offX = bossStand.x + 6.0f;
    offY = bossStand.y;
    offZ = bossStand.z;
    world = {{9, Seen{true, true}}};
    {
        Run r = Start(&bossPlan, 1);
        Facts far = bossFacts(50.0f, true);
        std::string const wait = Tick(r, far, kTickMs);
        bool const held = wait.empty() && r.note.find("boss 3976 patrols: waiting at the stand") != std::string::npos;
        Facts near = bossFacts(28.0f, true);
        std::string const shot = Tick(r, near, kTickMs);
        Run old = Start(&bossPlan, 1);
        Facts o = bossFacts(28.0f, false);
        std::string const oldOrder = Tick(old, o, kTickMs);
        if (!held || shot != "pullback 9" || !oldOrder.empty())
            failures.push_back("#942 r2: a boss stand pull must hold out of shot and fire in shot with sight (unfilled: wait); got '" +
                wait + "', '" + shot + "', unfilled '" + oldOrder + "' (" + old.note + ")");
    }
    // #1028: the patrol's lap from its waypoint path comes with the read (UnitFact::cycleMs), through the real policy: a
    // 248 s lap holds the out-of-shot row past the old 90 s and 180 s, two laps (605 s) on the pause path (the Dire Maul West
    // Protector was pulled plainly from 73.5 yd after 90 s); a lap the glue could not read (0) keeps the 90 s.
    {
        world = {{9, Seen{true, false, 248000}}};
        Facts lap = pullFacts(73.5f, true);
        bool const read1 = lap.units.front().cycleMs == 248000;
        Run r = Start(&pullPlan, 1);
        Facts f = lap;
        f.stragglerPull = false;
        std::string order;
        for (int i = 0; i < 200 && order.empty() && r.state == State::Running; ++i)
            order = Tick(r, f, kTickMs);
        bool const heldPast180 = order.empty() && r.state == State::Running && r.step == 1 &&
            r.note.find("[patrol wait 605 s (2 x lap 248 s)]") != std::string::npos;
        world = {{9, Seen{true, false, 0}}};
        Facts unread = pullFacts(73.5f, true);
        unread.standPullPlainFallback = true; // AiPlayerbot.DungeonRunStandPullPlainFallback: the plain pull (off: a pause)
        Run u = Start(&pullPlan, 1);
        std::string uorder;
        for (int i = 0; i < 95 && u.state == State::Running; ++i)
        {
            uorder = Tick(u, unread, kTickMs);
            if (u.note.find("plain pull") != std::string::npos)
                break;
        }
        if (!read1 || !heldPast180 || unread.units.front().cycleMs != 0 ||
            u.note.find("never came into shot (29.0 yd) in 90 s: plain pull") == std::string::npos)
            failures.push_back("#1028: a read lap must size the stand pull's patrol wait (248 s: two laps 605 s, held past 200 s; unread: 90 s); got '" +
                order + "' (" + r.note + ") and '" + uorder + "' (" + u.note + ")");
        // The other patrols carry their lap too (fx::FillStandPatrols): the hold on one is two of ITS laps.
        fx::StandPatrolObs lane;
        lane.handle = 30;
        lane.entry = 10471;
        lane.x = stand.x;
        lane.y = stand.y - 18.0f;
        lane.z = stand.z;
        lane.distLead = 18.0f;
        lane.hostile = true;
        lane.alive = true;
        lane.ownWaypoint = true;
        Run sr = Start(&pullPlan, 1);
        Facts sf = pullFacts(22.0f, true);
        std::size_t laps = 0;
        std::vector<fx::StandPatrolObs> const two = {lane, [&] { auto o = lane; o.handle = 31; o.z = stand.z + 40.0f; return o; }()};
        fx::FillStandPatrols(sf, sr, pull.z, two, [&laps](std::uint64_t handle) -> std::uint32_t
        {
            ++laps;
            return handle == 30 ? 220000 : 1;
        });
        // the patrol on another floor is dropped before its lap is read
        if (sf.standPatrols.size() != 1 || sf.standPatrols.front().cycleMs != 220000 || laps != 1)
            failures.push_back("#1028: Facts::standPatrols must carry the other patrol's lap (UnitFact::cycleMs)");
    }
    // No shot (a plain row, or no ranged pull): the read asks nothing and leaves the defaults.
    Facts plain;
    plain.units.resize(3);
    world = {{0, Seen{true, true}}};
    if (fx::FillStandPullUnits(plain, read) != 0 || plain.units.front().patrols)
        failures.push_back("#942 r2: a row with no shot must read nothing");
    // #942 r3: in combat (both gates return at once) nothing is read; a unit listed twice is read once a tick.
    {
        std::size_t calls = 0;
        auto counted = [&](std::uint64_t handle, bool wantLos, fx::StandPullUnitObs& o)
        {
            ++calls;
            read(handle, wantLos, o);
        };
        world = {{9, Seen{true, true}}};
        Facts fight = pullFacts(20.0f, false);
        fight.anyInCombat = true;
        bool const quiet = fx::FillStandPullUnits(fight, counted) == 0 && calls == 0 && !fight.units.front().patrols;
        Facts twice = pullFacts(20.0f, false);
        twice.patrollers = twice.units;
        std::size_t const losAsked = fx::FillStandPullUnits(twice, counted);
        bool const once = calls == 1 && losAsked == 1 && twice.patrollers.front().losLead && twice.patrollers.front().patrols &&
            twice.units.front().losLead;
        if (!quiet || !once)
            failures.push_back("#942 r3: the stand-pull read must ask nothing in combat and read a unit in two lists once; got " +
                std::to_string(calls) + " reads");
    }
    // #943: Facts::standPatrols (fx::FillStandPatrols) on Forever's keys. Scholomance's first room: the lane patroller 10471
    // (not one of the row's entries) walks 18 yd south of the stand while the pack's unit is in shot.
    {
        auto obs = [&](std::uint64_t handle, std::uint32_t entry, float dist, float z)
        {
            fx::StandPatrolObs o;
            o.handle = handle;
            o.entry = entry;
            o.x = stand.x;
            o.y = stand.y - dist;
            o.z = z;
            o.distLead = dist;
            o.hostile = true;
            o.alive = true;
            o.ownWaypoint = true;
            return o;
        };
        fx::StandPatrolObs const lane = obs(30, 10471, 18.0f, stand.z);
        world = {{9, Seen{true, true}}};
        // 1. The fill: the lane patroller kept; a patrol on another floor (16 yd over the stand and 18 over the row), the
        // row's own unit, a static unit, one in a fight, a friendly one and one past the scan are not.
        {
            Run r = Start(&pullPlan, 1);
            Facts f = pullFacts(22.0f, true);
            fx::StandPatrolObs upstairs = obs(31, 10471, 12.0f, stand.z + 16.0f);
            fx::StandPatrolObs ownUnit = obs(9, 14750, 22.0f, pull.z);
            fx::StandPatrolObs still = obs(32, 10475, 15.0f, stand.z);
            still.ownWaypoint = false;
            fx::StandPatrolObs fighting = obs(33, 10471, 15.0f, stand.z);
            fighting.inCombat = true;
            fx::StandPatrolObs friendly = obs(34, 10471, 15.0f, stand.z);
            friendly.hostile = false;
            fx::StandPatrolObs farOut = obs(35, 10471, fx::StandPatrolScanYd(f, r) + 1.0f, stand.z);
            fx::StandPatrolObs follower = obs(36, 10472, 25.0f, pull.z);
            follower.ownWaypoint = false;
            follower.followsWaypointLeader = true;
            std::size_t const n = fx::FillStandPatrols(f, r, pull.z,
                {upstairs, ownUnit, still, fighting, friendly, farOut, follower, lane});
            bool const ok = n == 2 && f.standPatrols.size() == 2 && f.standPatrols[0].guid == 30 &&
                f.standPatrols[0].entry == 10471 && f.standPatrols[0].hostile && f.standPatrols[0].distLead == 18.0f &&
                f.standPatrols[0].y == stand.y - 18.0f && f.standPatrols[0].z == stand.z && f.standPatrols[1].guid == 36;
            if (!ok)
                failures.push_back("#943: the fill must keep the lane patroller and a waypoint follower on the row's floor only, "
                                   "nearest first; got " + std::to_string(n));
            // The cap: 20 patrols on the floor, the 16 nearest kept.
            std::vector<fx::StandPatrolObs> many;
            for (std::uint64_t i = 0; i < 20; ++i)
                many.push_back(obs(100 + i, 10471, 50.0f - static_cast<float>(i), stand.z));
            std::size_t const capped = fx::FillStandPatrols(f, r, pull.z, many);
            bool const nearest = capped == fx::kMaxStandPatrols && f.standPatrols.front().guid == 119 &&
                f.standPatrols.back().guid == 104;
            if (!nearest)
                failures.push_back("#943: the fill must keep the " + std::to_string(fx::kMaxStandPatrols) + " nearest; got " +
                    std::to_string(capped));
            // The plain pull's target can lie past the shot: the gate's release pulls it where it stands, and its way runs
            // from that target to the lead bot, so a patrol on the way stands far from the lead bot too. A 30 yd shot, a
            // target 58 yd out and the patrol 75.7 yd out (16 yd off the target's way): the shot-sized 68 yd scan listed
            // neither and the policy pulled into it; the scan must reach the target's way (58 + the 30 yd clearance).
            Facts distant = pullFacts(58.0f, true);
            distant.units.front().x = stand.x + 58.0f; // 58 yd east of the lead bot: out of the 30 yd shot
            distant.units.front().y = stand.y;
            Run distantRun = Start(&pullPlan, 1);
            float const shotScan = std::max(DungeonRun::kStandPullClearMaxYd,
                distant.leadShotYd + DungeonRun::kStandPullPathClearYd) + DungeonRun::kStandPullStepOffYd;
            fx::StandPatrolObs farLane = obs(37, 10471, 75.7f, stand.z);
            farLane.x = stand.x + 74.0f; // 16 yd off the way to the target
            farLane.y = stand.y - 16.0f;
            std::size_t const farKept = fx::FillStandPatrols(distant, distantRun, pull.z, {farLane});
            float const farScan = fx::StandPatrolScanYd(distant, distantRun);
            bool const farOk = farScan >= 75.7f && shotScan < 75.7f && farKept == 1 && distant.standPatrols.size() == 1 &&
                distant.standPatrols.front().guid == 37;
            if (!farOk)
                failures.push_back("#943: a patrol on a distant plain pull's way must be read (58 yd target, 75.7 yd patrol, "
                                   "16 yd off its way); scan " + std::to_string(farScan) + " yd (the shot's " +
                                   std::to_string(shotScan) + "), kept " + std::to_string(farKept));
            // The release's other targets are in none of the three lists: the away formation's known unit
            // (Facts::packNearestLeft) and a survivor the step's fight record holds (Facts::stepFightUnits). Their ways
            // run to the lead bot too, so a patrol on one stands as far out as the target does: 80 yd out and 75.7 yd
            // off the lead bot behind the empty lists' 68 yd scan listed nothing, an empty clearance read.
            auto scanCase = [&](const char* what, Facts& caseF, Run& caseRun) -> bool
            {
                fx::StandPatrolObs lane = obs(38, 10471, 75.7f, stand.z);
                lane.x = stand.x + 74.0f; // 16 yd off the 80 yd way
                lane.y = stand.y - 16.0f;
                float const scan = fx::StandPatrolScanYd(caseF, caseRun);
                std::size_t const keptN = fx::FillStandPatrols(caseF, caseRun, pull.z, {lane});
                bool const ok = scan >= 110.0f && keptN == 1 && caseF.standPatrols.size() == 1 &&
                    caseF.standPatrols.front().guid == 38;
                if (!ok)
                    failures.push_back(std::string("#943: a patrol on the way of ") + what + " must be read (80 yd target, "
                        "75.7 yd patrol, 16 yd off its way); scan " + std::to_string(scan) + " yd, kept " +
                        std::to_string(keptN));
                return ok;
            };
            {
                Facts away = pullFacts(22.0f, true);
                away.units.clear();
                away.packNearestLeft.guid = 77;
                away.packNearestLeft.entry = 14750;
                away.packNearestLeft.formation = 100; // the pack's own formation, alive out of the read
                away.packNearestLeft.x = stand.x + 80.0f;
                away.packNearestLeft.y = stand.y;
                away.packNearestLeft.z = pull.z;
                Run awayRun = Start(&pullPlan, 1);
                scanCase("the away formation's known unit", away, awayRun);
            }
            {
                Facts survivor = pullFacts(22.0f, true);
                survivor.units.clear();
                OwnUnitFact held;
                held.guid = 91;
                held.state = OwnUnitState::Alive;
                held.entry = 14750;
                held.x = stand.x + 80.0f;
                held.y = stand.y;
                held.z = pull.z;
                held.health = 40;
                held.hostile = true;
                held.attackable = true;
                survivor.stepFightUnits = {held};
                Run survivorRun = Start(&pullPlan, 1);
                scanCase("a survivor the step's fight record holds", survivor, survivorRun);
            }
            // Not read: in a fight, no shot, a boss stand-pull row, a plain row (the list stays empty).
            Facts fight = pullFacts(22.0f, true);
            fight.anyInCombat = true;
            Facts noShot = pullFacts(22.0f, true);
            noShot.leadShotYd = 0.0f;
            Run bossRun = Start(&bossPlan, 1);
            Facts bossF = bossFacts(28.0f, true);
            if (fx::FillStandPatrols(fight, r, pull.z, {lane}) != 0 || fx::FillStandPatrols(noShot, r, pull.z, {lane}) != 0 ||
                fx::FillStandPatrols(bossF, bossRun, boss.z, {lane}) != 0 || !fight.standPatrols.empty())
                failures.push_back("#943: the fill must read nothing in a fight, without a shot or on a boss row");
            // The nearest-first cut must not drop the patrol that stands on the way a pull runs. A target 58 yd
            // east, sixteen closer patrols behind the lead bot (off every way), and the blocker 17.9 yd off the target's
            // way: the blocker is kept first, and the gate holds with it. (The 16 nearest displaced it, and the release
            // pulled through it.)
            {
                Facts wayF = pullFacts(58.0f, true);
                wayF.units.front().x = stand.x + 58.0f;
                wayF.units.front().y = stand.y;
                Run wayRun = Start(&pullPlan, 1);
                std::vector<fx::StandPatrolObs> crowd;
                for (std::uint64_t i = 0; i < 16; ++i)
                {
                    fx::StandPatrolObs o = obs(200 + i, 10475, 31.0f + static_cast<float>(i) * 0.2f, stand.z);
                    o.x = stand.x - 5.0f; // behind the lead bot: off every way
                    crowd.push_back(o);
                }
                fx::StandPatrolObs route = obs(50, 10471, 34.9f, stand.z);
                route.x = stand.x + 30.0f; // 17.9 yd off the target's way
                route.y = stand.y - 17.9f;
                crowd.push_back(route);
                std::size_t const keptN = fx::FillStandPatrols(wayF, wayRun, pull.z, crowd);
                if (keptN != fx::kMaxStandPatrols || wayF.standPatrols.front().guid != 50)
                    failures.push_back("the fill must keep the patrol on the pull's way before the nearer "
                                       "off-way ones; got " + std::to_string(keptN));
                std::string const firstOrder = Tick(wayRun, wayF, kTickMs); // the units that walk no patrol wait for the blocker
                std::string const waitOrder = Tick(wayRun, wayF, kTickMs);
                if (!firstOrder.empty() || !waitOrder.empty() || wayRun.state != State::Running ||
                    wayRun.standPullBlockerGuid != 50)
                    failures.push_back("a patrol 17.9 yd off the way of a distant release target must be the "
                                       "blocker the gate waits for; blocker " +
                        std::to_string(wayRun.standPullBlockerGuid) + " ('" + waitOrder + "', " + wayRun.note + ")");
                // ... and a target's own floor is in the scan's band: a target 8 yd above the stand, its blocker 11 yd
                // above (3 yd above the target, 2.2 yd off the way) is read, where the lead's and the row's floors alone
                // dropped it.
                Facts upF = pullFacts(58.0f, true);
                upF.units.front().x = stand.x + 58.0f;
                upF.units.front().y = stand.y;
                upF.units.front().z = stand.z + 8.0f;
                Run upRun = Start(&pullPlan, 1);
                fx::StandPatrolObs above = obs(51, 10471, 34.9f, stand.z + 11.0f);
                above.x = stand.x + 30.0f;
                above.y = stand.y - 2.2f;
                std::size_t const aboveKept = fx::FillStandPatrols(upF, upRun, pull.z, {above});
                Tick(upRun, upF, kTickMs);
                std::string const aboveWait = Tick(upRun, upF, kTickMs);
                if (aboveKept != 1 || upF.standPatrols.front().guid != 51 || !aboveWait.empty() ||
                    upRun.standPullBlockerGuid != 51)
                    failures.push_back("a blocker on the way of a target above the stand must be read and hold "
                                       "(target 8 yd up, blocker 11 yd up, 2.2 yd off the way); kept " +
                        std::to_string(aboveKept) + ", blocker " + std::to_string(upRun.standPullBlockerGuid) + " (" +
                        upRun.note + ")");
            }
        }
        // 2. Through the policy: the lane patroller 18 yd off holds the in-shot pull; the unfilled list (33f86ab3b's glue)
        // pulls at once with it there (the Scholomance fight it joined). Walked off, the pull goes out.
        {
            Run r = Start(&pullPlan, 1);
            Facts f = pullFacts(22.0f, true);
            fx::FillStandPatrols(f, r, pull.z, {lane});
            std::string const wait = Tick(r, f, kTickMs);
            bool const held = wait.empty() && r.note.find("waiting for 10471") != std::string::npos;
            Facts gone = pullFacts(22.0f, true);
            fx::FillStandPatrols(gone, r, pull.z, {obs(30, 10471, 75.0f, stand.z)});
            std::string const shot = Tick(r, gone, kTickMs);
            Run old = Start(&pullPlan, 1);
            Facts o = pullFacts(22.0f, true);
            std::string const oldOrder = Tick(old, o, kTickMs);
            if (!held || !gone.standPatrols.empty() || shot != "pullback 9" || oldOrder != "pullback 9")
                failures.push_back("#943: the lane patroller must hold the in-shot pull until it walks off; got '" + wait + "' (" +
                    r.note + ") then '" + shot + "', unfilled '" + oldOrder + "'");
        }
        // 3. It never walks off: 180 s (PatrolCycleWaitMs x2), one tick naming it, then the pull from the stand; no pause.
        {
            Run r = Start(&pullPlan, 1);
            std::string order;
            std::uint32_t ms = 0;
            while (order.empty() && r.state == State::Running && ms < DungeonRun::kStandPullWaitMs)
            {
                Facts f = pullFacts(22.0f, true);
                fx::FillStandPatrols(f, r, pull.z, {lane});
                order = Tick(r, f, kTickMs);
                ms += kTickMs;
            }
            bool const bound = order == "pullback 9" && r.state == State::Running && ms == 2 * DungeonRun::kPatrolPullCycleMs + kTickMs;
            if (!bound)
                failures.push_back("#943: a lane patroller that never leaves must hold the in-shot pull 180 s, then pull; got '" +
                    order + "' after " + std::to_string(ms) + " ms (" + r.note + ")");
        }
    }
    // #942 r7: the row's own formations on Forever. (a) The read: a stand-pull row's units carry their formation, the pack
    // spawns' formations fill Facts::standPullOwnRead / standPullOwnAlive, the scope drops another formation walking
    // through the radius; a plain row's units carry none and nothing is read. (b) The DME seq 22 shape through the policy:
    // the group out past the band holds at the stand (no "pack cleared"). (c) FillStandPatrols: an escort of another
    // entry in the pick's formation, a creature of the pack spawns' formation and an unattackable patrol are no other
    // patrol; the kept patrol carries its formation.
    {
        Run r = Start(&pullPlan, 1);
        ScriptWorld sw;
        sw.Prepare(r);
        sw.mobs.clear();
        sw.x = stand.x; sw.y = stand.y; sw.z = stand.z;
        Mob rider;
        rider.handle = 9; rider.entry = 14750; rider.x = pull.x; rider.y = pull.y; rider.z = pull.z;
        rider.formation = 0x3e; rider.formationSpawn = 7001; rider.packSpawn = true;
        Mob bat = rider;
        bat.handle = 68; bat.entry = 11368; bat.x = pull.x + 60.0f; bat.packSpawn = true; // its loop's far side
        Mob through = rider;
        through.handle = 77; through.formation = 0x50; through.formationSpawn = 7002; through.packSpawn = false;
        through.x = pull.x + 1.0f;
        through.ownWaypoint = true; // walks through on its loop: its spawn is elsewhere (the scripted world reads none)
        sw.mobs = {rider, bat, through};
        fx::LeadView lead; lead.x = stand.x; lead.y = stand.y; lead.z = stand.z; lead.alive = true; lead.mapId = pullPlan.map;
        DungeonRun::MoveProbeCache probe;
        Facts f;
        fx::ReadStepFacts(f, r, lead, probe, sw);
        bool const read = f.standPullOwnRead == std::vector<std::uint64_t>{0x3e} &&
            f.standPullOwnAlive == std::vector<std::uint64_t>{0x3e} && f.units.size() == 2 &&
            f.units[0].formation == 0x3e && f.units[1].formation == 0x50;
        // The row's own creatures by spawn id reach the run (the chase veto's exemption): the pack spawns' (9, 68) and their
        // formation's leader (7001), never the walk-through patrol's (77, its spawn is elsewhere).
        bool const ownSpawnIds = f.standPullOwnSpawns == std::vector<std::uint32_t>{9, 68} &&
            f.standPullOwnFormations == std::vector<std::uint32_t>{7001};
        DungeonRun::KeepChaseOwnSpawns(r, f);
        bool const ownKept = r.standChaseOwnStep == r.step && r.standChaseOwnSpawns == std::vector<std::uint32_t>{9, 68} &&
            r.standChaseOwnFormations == std::vector<std::uint32_t>{7001} && DungeonRun::StandChaseVetoOwnUnit(r, 68, 0, false) &&
            DungeonRun::StandChaseVetoOwnUnit(r, 79, 7001, false) && DungeonRun::StandChaseVetoOwnUnit(r, 0, 0, true) &&
            !DungeonRun::StandChaseVetoOwnUnit(r, 77, 7002, false);
        DungeonRun::ScopeStandPullFacts(r, f);
        bool const scoped = f.units.size() == 1 && f.units.front().guid == 9;
        Facts plainRead;
        Run before = Start(&pullPlan, 0); // the move row before it: no stand-pull read
        sw.Prepare(before);
        sw.mobs = {rider, bat, through};
        fx::ReadStepFacts(plainRead, before, lead, probe, sw);
        bool const plainNone = plainRead.standPullOwnRead.empty() && plainRead.standPullOwnAlive.empty() &&
            plainRead.standPullOwnSpawns.empty() && plainRead.standPullOwnFormations.empty();
        if (!read || !ownSpawnIds || !ownKept || !scoped || !plainNone)
            failures.push_back("#942 r7: a stand-pull row must read its formations (own read/alive, units' formation) and scope "
                               "out another formation; a plain row reads none; got read " + std::to_string(f.standPullOwnRead.size()) +
                               " alive " + std::to_string(f.standPullOwnAlive.size()) + " units " + std::to_string(f.units.size()) +
                               " scoped " + std::to_string(scoped) + " plain " + std::to_string(plainNone) + " own " +
                               std::to_string(ownSpawnIds) + " kept " + std::to_string(ownKept));
        // (b) The group away: nothing listed, the own formation alive: the row holds at the stand.
        Run held = Start(&pullPlan, 1);
        Facts away = pullFacts(22.0f, false);
        away.units.clear();
        away.packClearMarginYd = 14.5f;
        away.packClearRepulls = 3;
        std::vector<fx::StandPullOwnObs> own(1);
        own[0].formation = 0x3e;
        own[0].alive = true;
        fx::FillStandPullOwn(away, own);
        fx::FillStandPullOwn(away, own); // each formation once
        DungeonRun::ScopeStandPullFacts(held, away);
        std::string const order = Tick(held, away, kTickMs);
        bool const holds = order.empty() && held.step == 1 && held.state == State::Running && away.standPullOwnRead.size() == 1 &&
            held.note.find("is alive out of sight: waiting at the stand") != std::string::npos;
        Run old = Start(&pullPlan, 1);
        Facts unfilled = pullFacts(22.0f, false);
        unfilled.units.clear();
        Tick(old, unfilled, kTickMs);
        if (!holds || old.step != 2)
            failures.push_back("#942 r7: the own group away must hold the row at the stand (unfilled: pack cleared); got '" +
                order + "' (" + held.note + "), unfilled step " + std::to_string(old.step));
        // (b2) The same formation stealthed (the gallery Spectres, Greater Invisibility 16380): the read lists it in
        // Facts::standPullOwnStealthed only while every alive body of the row's own spawns is stealthed and none is in
        // combat, and the row is then passed ("walked through a stealthed pack") instead of the 600 s wait and its pause.
        {
            auto readStealth = [&](bool riderStealth, bool batStealth, bool batCombat, Run& out)
            {
                out = Start(&pullPlan, 1);
                ScriptWorld w2;
                w2.Prepare(out);
                Mob r2 = rider, b2 = bat;
                r2.stealthed = riderStealth;
                b2.stealthed = batStealth;
                b2.inCombat = batCombat;
                w2.mobs = {r2, b2};
                w2.x = stand.x; w2.y = stand.y; w2.z = stand.z;
                Facts rf;
                fx::ReadStepFacts(rf, out, lead, probe, w2);
                return rf;
            };
            // A visible escort of the same formation that the row does not list (no pack spawn, so no own observation): the
            // formation is not stealthed whatever the listed bodies carry (partial observation = unknown = the wait as before).
            Run escortR;
            Facts escortFacts;
            {
                escortR = Start(&pullPlan, 1);
                ScriptWorld w3;
                w3.Prepare(escortR);
                Mob r3 = rider, b3 = bat, escort = rider;
                r3.stealthed = b3.stealthed = true;
                escort.handle = 90; escort.packSpawn = false; escort.stealthed = false; escort.x = pull.x + 3.0f;
                w3.mobs = {r3, b3, escort};
                w3.x = stand.x; w3.y = stand.y; w3.z = stand.z;
                fx::ReadStepFacts(escortFacts, escortR, lead, probe, w3);
            }
            // A mixed pack: the loaded stealthed formation and an own spawn the map has no body for (grid not loaded, no respawn
            // pending): unread is not stealthed, the wait as before. A dead one (respawn pending) is accounted for.
            Run unreadR, deadR;
            Facts unreadFacts, deadFacts;
            for (bool pending : {false, true})
            {
                Run& run = pending ? deadR : unreadR;
                run = Start(&pullPlan, 1);
                ScriptWorld w4;
                w4.Prepare(run);
                Mob r4 = rider, b4 = bat, far = rider;
                r4.stealthed = b4.stealthed = true;
                far.handle = 95; far.formation = 0x77; far.formationSpawn = 7003; far.packSpawn = true; far.spawnLoaded = false;
                far.respawnPending = pending;
                w4.mobs = {r4, b4, far};
                w4.x = stand.x; w4.y = stand.y; w4.z = stand.z;
                fx::ReadStepFacts(pending ? deadFacts : unreadFacts, run, lead, probe, w4);
            }
            // A configured member of the formation that is not loaded (an escort outside the row's spawn list, no body, no respawn
            // pending) is unknown: the loaded stealthed bodies do not make the formation stealthed. With its respawn pending it is
            // dead and accounted for.
            Run unloadedR, deadEscortR;
            Facts unloadedFacts, deadEscortFacts;
            for (bool pending : {false, true})
            {
                Run& run = pending ? deadEscortR : unloadedR;
                run = Start(&pullPlan, 1);
                ScriptWorld w5;
                w5.Prepare(run);
                Mob r5 = rider, b5 = bat, gone = rider;
                r5.stealthed = b5.stealthed = true;
                gone.handle = 96; gone.packSpawn = false; gone.spawnLoaded = false; gone.respawnPending = pending;
                w5.mobs = {r5, b5, gone};
                w5.x = stand.x; w5.y = stand.y; w5.z = stand.z;
                fx::ReadStepFacts(pending ? deadEscortFacts : unloadedFacts, run, lead, probe, w5);
            }
            // A despawned corpse (an own spawn, respawn pending) of formation 0x77 whose escort stands visible outside the read, and a
            // second formation (0x3e) fully stealthed: the escort's formation is not accounted for, so the row is not passed. With the
            // escort stealthed too, the pass stands.
            Facts corpseFacts[2];
            for (int stealthEscort = 0; stealthEscort < 2; ++stealthEscort)
            {
                Run run = Start(&pullPlan, 1);
                ScriptWorld w6;
                w6.Prepare(run);
                Mob r6 = rider, b6 = bat, corpse = rider, escort = rider;
                r6.stealthed = b6.stealthed = true;
                corpse.handle = 97; corpse.formation = 0x77; corpse.formationSpawn = 7004; corpse.packSpawn = true;
                corpse.spawnLoaded = false; corpse.respawnPending = true; corpse.alive = false;
                escort.handle = 98; escort.formation = 0x77; escort.packSpawn = false; escort.stealthed = stealthEscort == 1;
                escort.x = pull.x + 4.0f;
                w6.mobs = {r6, b6, corpse, escort};
                w6.x = stand.x; w6.y = stand.y; w6.z = stand.z;
                fx::ReadStepFacts(corpseFacts[stealthEscort], run, lead, probe, w6);
            }
            // A single formation whose only row-owned spawn is dead and whose surviving escort is stealthed and outside the pull
            // read: the same pass evidence while the corpse is still loaded and after it despawned (respawn pending).
            Facts survivorFacts[2];
            for (int despawned = 0; despawned < 2; ++despawned)
            {
                Run run = Start(&pullPlan, 1);
                ScriptWorld w7;
                w7.Prepare(run);
                Mob corpse = rider, escort = rider;
                corpse.handle = 99; corpse.formation = 0x88; corpse.formationSpawn = 7005; corpse.packSpawn = true; corpse.alive = false;
                corpse.spawnLoaded = despawned == 0; corpse.respawnPending = despawned == 1;
                escort.handle = 100; escort.formation = 0x88; escort.packSpawn = false; escort.stealthed = true; escort.x = pull.x + 4.0f;
                w7.mobs = {corpse, escort};
                w7.x = stand.x; w7.y = stand.y; w7.z = stand.z;
                fx::ReadStepFacts(survivorFacts[despawned], run, lead, probe, w7);
            }
            // The member snapshot is bounded: a fresh one stands, one past kFormationIndexMaxAgeMs or over spawn data of another size
            // (a visible escort added by a GM after it was built) is rebuilt, and never-built is stale.
            bool const indexBounded = fx::FormationIndexStale(false, 0, 0, 10, 10) &&
                !fx::FormationIndexStale(true, 5000, 1000, 10, 10) &&
                fx::FormationIndexStale(true, 1000 + fx::kFormationIndexMaxAgeMs, 1000, 10, 10) &&
                fx::FormationIndexStale(true, 2000, 1000, 11, 10);
            if (!indexBounded)
                failures.push_back("the formation member snapshot must be rebuilt when old or when the spawn data changed size");
            Run allR, someR, combatR;
            Facts const all = readStealth(true, true, false, allR);
            Facts const some = readStealth(true, false, false, someR);
            Facts const combat = readStealth(true, true, true, combatR);
            bool const listed = all.standPullOwnStealthed == std::vector<std::uint64_t>{0x3e} && some.standPullOwnStealthed.empty() &&
                combat.standPullOwnStealthed.empty() && f.standPullOwnStealthed.empty() && escortFacts.standPullOwnStealthed.empty() &&
                escortFacts.standPullOwnAlive == std::vector<std::uint64_t>{0x3e} &&
                unloadedFacts.standPullOwnStealthed.empty() && corpseFacts[0].standPullOwnStealthed.empty() &&
                survivorFacts[0].standPullOwnStealthed == std::vector<std::uint64_t>{0x88} &&
                survivorFacts[1].standPullOwnStealthed == std::vector<std::uint64_t>{0x88} &&
                corpseFacts[1].standPullOwnStealthed == std::vector<std::uint64_t>{0x3e, 0x77} && deadEscortFacts.standPullOwnStealthed == std::vector<std::uint64_t>{0x3e} &&
                unreadFacts.standPullOwnStealthed.empty() && deadFacts.standPullOwnStealthed == std::vector<std::uint64_t>{0x3e};
            auto carry = [&](Facts const& read, bool seen)
            {
                Facts g = pullFacts(22.0f, false); // the lead's own facts at the stand, the row's own read laid over them
                g.units.clear();
                g.seen = seen;
                g.standPullOwnRead = read.standPullOwnRead;
                g.standPullOwnAlive = read.standPullOwnAlive;
                g.standPullOwnStealthed = read.standPullOwnStealthed;
                return g;
            };
            Facts g = carry(all, false);
            DungeonRun::ScopeStandPullFacts(allR, g);
            Tick(allR, g, kTickMs);
            bool const passed = allR.step == 2 && allR.note.find("walked through a stealthed pack") != std::string::npos;
            Facts h = carry(some, false);
            DungeonRun::ScopeStandPullFacts(someR, h);
            Tick(someR, h, kTickMs);
            bool const waits = someR.step == 1 && someR.state == State::Running;
            if (!listed || !passed || !waits)
                failures.push_back("a stealthed own formation must be read (all bodies stealthed, none in combat) and passed, a "
                                   "half-stealthed one waited for; got listed " + std::to_string(listed) + " passed " +
                                   std::to_string(passed) + " (" + allR.note + ") waits " + std::to_string(waits));
            // Nearest alive own body distance from the row's point: the rider stands at the point, the bat 60 yd off; filled even when stealthed, -1 when none alive.
            float const expectedNearest = fx::Dist3(rider.x, rider.y, rider.z, pull.x, pull.y, pull.z);
            Facts deadOwn;
            fx::FillStandPullOwn(deadOwn, {});
            if (std::fabs(all.standPullOwnNearestYd - expectedNearest) > 0.05f || deadOwn.standPullOwnNearestYd >= 0.0f)
                failures.push_back("standPullOwnNearestYd must read the nearest alive own body distance from the row point, and -1 when none alive");
        }
        // (c) The other patrols.
        Facts pf = pullFacts(22.0f, true);
        pf.units.front().formation = 0x3e;
        pf.standPullOwnRead = {0x3e, 0x40};
        auto patrol = [&](std::uint64_t handle, std::uint32_t entry, float dist, std::uint64_t formation)
        {
            fx::StandPatrolObs o;
            o.handle = handle; o.entry = entry; o.x = stand.x; o.y = stand.y - dist; o.z = stand.z; o.distLead = dist;
            o.hostile = o.alive = o.ownWaypoint = true;
            o.formation = formation;
            return o;
        };
        fx::StandPatrolObs escort = patrol(21, 11360, 3.0f, 0x3e);   // another entry, the pick's formation
        fx::StandPatrolObs sibling = patrol(22, 11368, 30.0f, 0x40); // a pack spawn's formation out on its loop
        fx::StandPatrolObs trigger = patrol(23, 15384, 10.0f, 0x41); // a waypoint trigger: not attackable
        trigger.attackable = false;
        fx::StandPatrolObs lane = patrol(24, 10471, 18.0f, 0x42);
        Run pr = Start(&pullPlan, 1);
        std::size_t const n = fx::FillStandPatrols(pf, pr, pull.z, {escort, sibling, trigger, lane});
        bool const patrols = n == 1 && pf.standPatrols.front().guid == 24 && pf.standPatrols.front().formation == 0x42;
        Run er = Start(&pullPlan, 1);
        Facts ef = pullFacts(22.0f, true);
        ef.units.front().formation = 0x3e;
        fx::FillStandPatrols(ef, er, pull.z, {escort});
        std::string const escortOrder = Tick(er, ef, kTickMs);
        if (!patrols || escortOrder != "pullback 9")
            failures.push_back("#942 r7: an escort in the pick's formation, a pack formation and an unattackable patrol must not "
                               "hold the row; got " + std::to_string(n) + " kept, escort order '" + escortOrder + "'");
    }
    // #942 r8: the row's own spawns follow the read's authored-spawn rule (StandPullOwnSpawnIds). (a) Radius 4: a spawn
    // of the row's unnamed entry 0.8 yd past the radius that a later row owns is not the row's; one in the radius no later
    // row owns is (today's rule); a spawn of an entry the unit rows name that is not one of its matches is not. (b) ZG 0/41:
    // radius 40, row 43's 10-pack member 40.8 yd off is not the row's, named or not; the matched spawn is. (c) Through the
    // policy: that later pack alive and the row's own dead does not hold the row; the matched group alive does (DME seq 22).
    {
        auto nearSpawn = [&](std::uint32_t id, std::uint32_t entry, float dx)
        {
            fx::StandPullSpawnNear s;
            s.spawnId = id; s.entry = entry; s.x = pull.x + dx; s.y = pull.y; s.z = pull.z;
            return s;
        };
        ai::PlanStep laterA = pull;
        laterA.flags = 0;
        laterA.x = pull.x + 8.0f;
        laterA.entries = {11368};
        laterA.radius = 6.0f;
        ai::DungeonPlan planA = pullPlan;
        planA.steps = {stand, pull, laterA, after};
        std::vector<std::uint32_t> const idsA = fx::StandPullOwnSpawnIds(pull, &planA, 1, ai::kPlanFlagHorde, {101},
            {14750}, {nearSpawn(102, 11368, 4.8f), nearSpawn(103, 11368, -4.5f), nearSpawn(104, 14750, 1.0f)});
        ai::PlanStep pull41 = pull;
        pull41.radius = 40.0f;
        ai::PlanStep later43 = pull;
        later43.flags = 0;
        later43.x = pull.x + 50.0f;
        later43.radius = 15.0f;
        ai::DungeonPlan plan41 = pullPlan;
        plan41.steps = {stand, pull41, later43, after};
        std::vector<fx::StandPullSpawnNear> const pack43 = {nearSpawn(202, 11368, 40.8f), nearSpawn(203, 14750, 36.5f)};
        std::vector<std::uint32_t> const named41 =
            fx::StandPullOwnSpawnIds(pull41, &plan41, 1, ai::kPlanFlagHorde, {201}, {11368, 14750}, pack43);
        std::vector<std::uint32_t> const unnamed41 =
            fx::StandPullOwnSpawnIds(pull41, &plan41, 1, ai::kPlanFlagHorde, {201}, {}, pack43);
        bool const pick = idsA == std::vector<std::uint32_t>{101, 103} && named41 == std::vector<std::uint32_t>{201} &&
            unnamed41 == std::vector<std::uint32_t>{201};
        // (c) Each id its own formation; 201 (the row's) alive or dead, 202/203 (row 43's pack) alive.
        auto tick41 = [&](std::vector<std::uint32_t> const& ids, bool ownAlive, Run& r)
        {
            r = Start(&plan41, 1);
            Facts f = pullFacts(22.0f, false);
            f.units.clear();
            f.packClearMarginYd = 14.5f;
            f.packClearRepulls = 3;
            std::vector<fx::StandPullOwnObs> own;
            for (std::uint32_t id : ids)
            {
                fx::StandPullOwnObs o;
                o.formation = 0x1000 + id;
                o.alive = id != 201 || ownAlive;
                own.push_back(o);
            }
            fx::FillStandPullOwn(f, own);
            DungeonRun::ScopeStandPullFacts(r, f);
            return Tick(r, f, kTickMs);
        };
        Run later, own;
        tick41(unnamed41, false, later);
        std::string const ownOrder = tick41(named41, true, own);
        bool const laterGoes = later.step == 2 && later.note.find("waiting at the stand") == std::string::npos;
        bool const ownHolds = ownOrder.empty() && own.step == 1 && own.state == State::Running &&
            own.note.find("is alive out of sight: waiting at the stand") != std::string::npos;
        if (!pick || !laterGoes || !ownHolds)
            failures.push_back("#942 r8: a stand-pull row's own spawns must be its matched spawns and, of an entry no unit row "
                               "names, the radius spawns no later row owns; got radius-4 " + std::to_string(idsA.size()) +
                               " ids, 0/41 named " + std::to_string(named41.size()) + " unnamed " +
                               std::to_string(unnamed41.size()) + "; later pack step " + std::to_string(later.step) + " (" +
                               later.note + "), own group '" + ownOrder + "' (" + own.note + ")");
    }
    // #942 r10: a stand-pull row whose point lies out of sight of its stand (DME seq 5/22: 73-80 yd, past kSeeYd). With
    // the lead bot at the stand the glue reads the row's creatures although f.seen is false (UnseenStandPullRead): the
    // pack's unit at the point fills f.units, a static unit of another formation 15 yd from the stand fills
    // packNearestLeft. Off the stand (past kHoldReturnYd) nothing is read, as before. (Before r10: no units, no Left.)
    {
        ai::PlanStep farStand = stand;
        farStand.x = pull.x + 75.0f;
        farStand.y = pull.y;
        farStand.z = pull.z;
        ai::NormalizePlanStep(farStand);
        ai::DungeonPlan farPlan = pullPlan;
        farPlan.steps = {farStand, pull, after};
        Run r = Start(&farPlan, 1);
        ScriptWorld sw;
        sw.Prepare(r);
        Mob rider;
        rider.handle = 9; rider.entry = 14750; rider.x = pull.x; rider.y = pull.y; rider.z = pull.z;
        rider.formation = 0x3e; rider.packSpawn = true;
        Mob lone = rider;
        lone.handle = 68; lone.entry = 11368; lone.x = pull.x + 60.0f; lone.formation = 0x50; lone.packSpawn = false;
        auto readAt = [&](float leadX)
        {
            sw.mobs = {rider, lone};
            sw.x = leadX; sw.y = farStand.y; sw.z = farStand.z;
            fx::LeadView lead; lead.x = leadX; lead.y = farStand.y; lead.z = farStand.z; lead.alive = true;
            lead.mapId = farPlan.map;
            DungeonRun::MoveProbeCache probe;
            Facts f;
            fx::ReadStepFacts(f, r, lead, probe, sw);
            return f;
        };
        Facts const at = readAt(farStand.x);
        Facts const off = readAt(farStand.x + 12.0f);
        bool const unseenRead = !at.seen && at.units.size() == 1 && at.units.front().guid == 9 &&
            at.units.front().formation == 0x3e && at.packNearestLeft.guid == 68 && at.packNearestLeft.formation == 0x50 &&
            at.standPullOwnAlive == std::vector<std::uint64_t>{0x3e};
        bool const offNone = !off.seen && off.units.empty() && off.packNearestLeft.guid == 0;
        if (!unseenRead || !offNone)
            failures.push_back("#942 r10: a stand-pull row unseen from its stand must read its creatures at the stand (units, "
                               "packNearestLeft) and none off it; got seen " + std::to_string(at.seen) + " units " +
                               std::to_string(at.units.size()) + " left " + std::to_string(at.packNearestLeft.guid) +
                               ", off the stand units " + std::to_string(off.units.size()) + " left " +
                               std::to_string(off.packNearestLeft.guid));
    }
    if (failures.size() == before)
        std::printf("stand-pull unit reads (#942 r2): patroller holds then fires, static in shot fires, no sight falls back or "
                    "waits, boss holds then fires, %zu sight queries: ok\n", asked);
}

// #1517 r5/r6: the chase veto's exemption is the row's OWN records and nothing else. A map thread holds a live target's guid
// while the records keep the read's handles, so the host publishes them as full guids (fx::FillChaseRowOwn): the units the
// row's fight took (Run::stepOwnFought) and the pack its pull took (Run::joinerPack) — every recorded handle, whether the
// tick's unit read found it alive, dead or gone or never reached it behind kStepFightLookups — and both again after the
// policy's tick, which is what records a fight's units and a pull's pack during it. The row here is Maraudon's dryad pair (the
// policy test's own geometry): a unit 45 yd off the row's pack is 19 yd from the later larva row's point, so the tank is
// refused the reach there unless one of the row's own records names it.
void ChaseRowOwnChecks(std::vector<std::string>& failures)
{
    std::size_t const before = failures.size();
    ai::DungeonPlan plan;
    plan.map = 349;
    ai::PlanStep stand;
    stand.kind = ai::PlanStepKind::Move;
    stand.x = 895.500f;
    stand.y = -277.300f;
    stand.z = -45.730f;
    stand.leg = 0;
    ai::NormalizePlanStep(stand);
    ai::PlanStep row;
    row.kind = ai::PlanStepKind::Pull;
    row.x = 905.405f;
    row.y = -335.444f;
    row.z = -49.669f;
    row.entries = {11793};
    row.radius = 5.0f;
    row.flags = ai::kPlanFlagStandPull;
    row.leg = 0;
    ai::NormalizePlanStep(row);
    ai::PlanStep later = row;
    later.x = 918.644f;
    later.y = -355.717f;
    later.z = -50.476f;
    later.entries = {13533};
    later.flags = 0;
    ai::NormalizePlanStep(later);
    plan.steps = {stand, row, later};
    Run r = Start(&plan, 1);
    r.standLeashStep = r.step;
    r.standChaseFightStep = r.step; // the row's fight is on (the veto's own gate, tested in the policy suite)
    ai::StandChaseVeto const v = StandChaseVetoFor(r);
    float const ax = 908.0f, ay = -340.0f, az = -49.6f; // 45+ yd off the row's pack, 19 yd from the later row's point
    // The table the host resolves a handle through (its own handle -> the unit's guid).
    std::map<std::uint64_t, std::uint64_t> const handles = {{0xA1, 0x11}, {0xA2, 0xA2}, {0xA3, 0x33}, {0xA5, 0xA5}};
    auto publish = [&handles](Run const& run, std::unordered_set<std::uint64_t>& out)
    {
        fx::FillChaseRowOwn(run, [&handles](std::uint64_t handle, std::uint64_t& guid)
        {
            auto const it = handles.find(handle);
            if (it == handles.end())
                return false;
            guid = it->second;
            return true;
        }, out);
    };
    // The first read: the fight has the row's own unit, not the add yet, which joins 45 yd off near the later point. No unit
    // row, spawn id or formation of the row's is the add's, so the tank is refused the reach there.
    r.stepOwnFought = {0xA1};
    std::unordered_set<std::uint64_t> fought;
    publish(r, fought);
    bool const firstRead = fought.size() == 1 && fought.count(0x11) &&
        v.on && ai::StandChaseVetoed(v, ax, ay, az) && StandChaseVetoedUnit(v, r, 0, 0, fought.count(0xA2) != 0, ax, ay, az) &&
        StandChaseVetoedUnit(v, r, 9001, 9001, fought.count(0x9001) != 0, ax, ay, az);
    // The policy records the add during the tick and the host publishes again: the recorded unit is exempt at that spot, the
    // Agent that never joined (9001) is still held, and one of the row's own recorded units still is (it is the pack's).
    r.stepOwnFought = {0xA1, 0xA2};
    publish(r, fought);
    bool const taken = fought.size() == 2 && fought.count(0x11) && fought.count(0xA2) &&
        !StandChaseVetoedUnit(v, r, 0, 0, fought.count(0xA2) != 0, ax, ay, az) &&
        !StandChaseVetoedUnit(v, r, 0, 0, fought.count(0xA2) != 0, 906.332f, -335.134f, -49.578f) &&
        StandChaseVetoedUnit(v, r, 9001, 9001, fought.count(0x9001) != 0, ax, ay, az);
    // A unit the row's own pull took (Run::joinerPack, the target and pack the row ordered the tank to pull) is the row's
    // before any fight records it: the tank is sent to it and the veto only runs once the fight began, where its spot can be
    // inside the ring.
    r.stepOwnFought = {0xA1};
    r.joinerPack = {0xA5};
    publish(r, fought);
    bool const listed = fought.size() == 2 && fought.count(0xA5) &&
        !StandChaseVetoedUnit(v, r, 0, 0, fought.count(0xA5) != 0, ax, ay, az) &&
        StandChaseVetoedUnit(v, r, 9001, 9001, fought.count(0x9001) != 0, ax, ay, az);
    // Whatever the tick's unit read made of it decides nothing: a handle the state read found dead or gone, or never reached
    // behind kStepFightLookups, publishes as long as the table still answers it, and a handle the table dropped publishes
    // nothing (a guid no live target can carry any more).
    r.joinerPack.clear();
    r.stepOwnFought = {0xA1, 0xA2, 0xA3, 0xA4};
    publish(r, fought);
    bool const recordOnly = fought.size() == 3 && fought.count(0x33) && !fought.count(0xA4);
    // Each read follows the record both ways: the row's end clears it and the next publish exempts nothing.
    r.stepOwnFought.clear();
    publish(r, fought);
    bool const cleared = fought.empty() && StandChaseVetoedUnit(v, r, 0, 0, fought.count(0xA2) != 0, ax, ay, az);
    if (failures.size() == before && !(firstRead && taken && listed && recordOnly && cleared))
        failures.push_back("#1517 r5: the chase veto's exemption must be the row's own records published as full guids, every "
                           "recorded handle and only recorded ones, while the unit read and its lookup budget decide nothing; "
                           "got first-read " + std::to_string(firstRead) + " taken " + std::to_string(taken) + " listed " +
                           std::to_string(listed) + " record-only " + std::to_string(recordOnly) + " cleared " +
                           std::to_string(cleared));
    if (failures.size() == before)
        std::printf("chase veto own records (#1517 r5/r6): recorded add exempt at 45 yd, pulled pack exempt, unrecorded "
                    "Agent held, unresolved handle dropped: ok\n");
}

// The loot row's candidate corpses (Facts::lootCands): the world's list is copied as read, each with the party members whose own
// path does not reach it (unreachableFor: any member with a path may loot, so the lead's path alone never vetoes); not read while an
// order is out, over a corpse the run already remembers for the entry, or when the world cannot read.
void LootCorpseChecks(std::vector<std::string>& failures)
{
    ai::DungeonPlan plan;
    plan.name = "lootcase";
    plan.map = 230;
    ai::PlanStep step;
    step.leg = 0;
    step.seq = 0;
    step.kind = ai::PlanStepKind::Loot;
    step.entry = 9956;
    step.item = 11885;
    step.x = 1331.28f;
    step.y = -462.23f;
    step.z = -91.935f;
    ai::NormalizePlanStep(step);
    plan.steps.push_back(step);
    std::size_t const before = failures.size();
    auto cand = [&](std::uint64_t guid, float dx, bool planPoint)
    {
        DungeonRun::LootCandFact c;
        c.guid = guid;
        c.x = step.x + dx;
        c.y = step.y;
        c.z = step.z;
        c.planPoint = planPoint;
        c.lootable = true;
        c.hasItem = true;
        return c;
    };
    auto read = [&](bool known, bool orderOut, bool mark) -> Facts
    {
        ScriptWorld w;
        w.x = step.x + 10.0f;
        w.y = step.y;
        w.z = step.z;
        w.lootCorpsesKnown = known;
        w.lootCorpses = {cand(4242, 1.0f, true), cand(4243, 40.0f, false)};
        w.lootCorpses[1].unreachableFor = {"Tanky"};
        Run r = Start(&plan);
        r.orderSent = orderOut;
        if (mark)
            r.corpses[9956] = CorpseMark{ 0xF130000F88009C5Dull, step.x, step.y, step.z };
        Facts f;
        fx::LeadView lead;
        lead.x = w.x;
        lead.y = w.y;
        lead.z = w.z;
        lead.alive = true;
        lead.mapId = plan.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        return f;
    };
    Facts const list = read(true, false, false);
    if (!list.lootCandsRead || list.lootCands.size() != 2 || list.lootCands[0].guid != 4242 || !list.lootCands[0].planPoint ||
        list.lootCands[1].guid != 4243 || list.lootCands[1].planPoint || list.lootCands[1].x != step.x + 40.0f ||
        !list.lootCands[0].unreachableFor.empty() || list.lootCands[1].unreachableFor != std::vector<std::string>{"Tanky"} ||
        !list.lootCands[1].lootable || !list.lootCands[1].hasItem)
        failures.push_back("a loot row's candidate corpses must be copied as the world read them, with the members that have no path");
    // r10: a game object of the row's entry at its point (a chest sharing the entry with a creature) keeps the entry@point order: no corpse is named
    {
        ScriptWorld w;
        w.x = step.x + 10.0f; w.y = step.y; w.z = step.z;
        w.lootCorpsesKnown = true;
        w.lootChest = true;
        w.lootCorpses = {cand(4242, 1.0f, true)};
        Run r = Start(&plan);
        Facts f;
        fx::LeadView lead;
        lead.x = w.x; lead.y = w.y; lead.z = w.z;
        lead.alive = true;
        lead.mapId = plan.map;
        DungeonRun::MoveProbeCache probe;
        fx::ReadStepFacts(f, r, lead, probe, w);
        if (f.lootCandsRead || !f.lootCands.empty() || !f.lootObjectAtPoint)
            failures.push_back("a chest of the row's entry at its point: lootObjectAtPoint must be set and the corpse list must stay unread (the host takes the object first)");
    }
    Facts const unknown = read(false, false, false);
    if (unknown.lootCandsRead || !unknown.lootCands.empty())
        failures.push_back("a world that cannot read the corpses must leave the list unread (the entry@point order stands)");
    Facts const busy = read(true, true, false);
    if (busy.lootCandsRead || !busy.lootCands.empty())
        failures.push_back("no corpse list is read while the row has an order out");
    Facts const marked = read(true, false, true);
    if (marked.lootCandsRead || !marked.lootCands.empty())
        failures.push_back("a corpse the run already remembers for the entry stands: the row's own read must not run");
    // one member's path reading (fx::LootPathReaches): none, partial ending far short, partial ending near, a full path, unread
    fx::PathObs full;
    full.valid = true;
    fx::PathObs none = full;
    none.noPath = true;
    fx::PathObs farShort = full;
    farShort.incomplete = true;
    farShort.endX = step.x - 30.0f; farShort.endY = step.y; farShort.endZ = step.z;
    fx::PathObs nearEnd = farShort;
    nearEnd.endX = step.x - 3.0f;
    if (!fx::LootPathReaches(full, step.x, step.y, step.z) || fx::LootPathReaches(none, step.x, step.y, step.z) ||
        fx::LootPathReaches(farShort, step.x, step.y, step.z) || !fx::LootPathReaches(nearEnd, step.x, step.y, step.z) ||
        !fx::LootPathReaches(fx::PathObs(), step.x, step.y, step.z))
        failures.push_back("a member's path must read: full reaches, none and a partial ending 30 yd short do not, one ending 3 yd short does, unread is no verdict");
    // r9: a body just off the navmesh (no path to its centre) is still looted from where a member stands within the task's range, and
    // from a member whose path to the task's stand point reads; only a member with neither is unreachable
    if (!fx::LootMemberReaches(true, none, step.x, step.y, step.z) || !fx::LootMemberReaches(false, full, step.x - 1.5f, step.y, step.z) ||
        fx::LootMemberReaches(false, none, step.x - 1.5f, step.y, step.z) || fx::LootMemberReaches(false, farShort, step.x - 1.5f, step.y, step.z))
        failures.push_back("a member in range reaches whatever the path reads; one out of range needs its path to the stand point");
    if (failures.size() == before)
        std::printf("loot row candidate corpses: list copied with the members that have no path, unread world, order out and remembered corpse read nothing, path rule: ok\n");
}
}   // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: test_run_facts rows.tsv RUN-S6-F-FIELDS.tsv [--table]\n");
        return 2;
    }
    int failures = 0;
    auto fail = [&](std::string const& why) { ++failures; std::printf("FAIL: %s\n", why.c_str()); };

    std::string name;
    auto table = LoadPlan(argv[1], name);
    ai::DungeonPlan const* plan = table->Find(name);
    if (!plan)
    {
        std::printf("FAIL: plan not found in %s\n", argv[1]);
        return 1;
    }
    std::printf("plan %s: %zu steps\n", name.c_str(), plan->steps.size());

    // ---- the scenarios ----
    for (char const* scn : { "happy", "rest", "death", "wipe", "pack", "hop", "critter" })
    {
        Result res = RunScenario(plan, scn, 4000);
        std::printf("scenario %-6s ticks %4d step %zu/%zu state %s  orders:", scn, res.ticks, res.step, plan->steps.size(), StateName(res.state));
        for (auto const& kv : res.orders)
            std::printf(" %s=%d", kv.first.c_str(), kv.second);
        std::printf("  glue cost per tick: mean %lu us, max %lu us, path queries %u\n", (unsigned long)res.fillUs, (unsigned long)res.maxUs, res.paths);
        bool const walked = res.state == State::Done && res.step >= plan->steps.size();
        if (!walked)
            fail(std::string("scenario ") + scn + " did not walk the plan to its end");
    }

    {
        std::vector<std::string> bad;
        DirectChecks(plan, bad);
        LeadPullChecks(bad);
        StandShotChecks(bad);
        StandPullFillChecks(bad);
        ChaseRowOwnChecks(bad);
        LootCorpseChecks(bad);
        for (std::string const& b : bad)
            fail(b);
        std::printf("direct checks (forward, shortcut, anchor, unreadable path, boss search x10, lead floor, roll-up): %s\n", bad.empty() ? "ok" : "FAILED");
    }

    // ---- the coverage table ----
    struct Row { std::string field, cls, status; };
    std::vector<Row> rows;
    {
        std::ifstream in(argv[2]);
        std::string line;
        std::getline(in, line);
        while (std::getline(in, line))
        {
            auto c = Split(line, '\t');
            if (c.size() >= 4)
                rows.push_back(Row{ c[0], c[2], c[3] });
        }
    }
    std::set<std::string> declared;
#define TB_DECL(name) declared.insert(#name);
    TB_DCAP_FIELDS_Facts(TB_DECL)
#undef TB_DECL
    declared.insert("pointLiquid");
    declared.insert("lootAheadPackUnits");
    if (rows.size() != declared.size())
        fail("the table has " + std::to_string(rows.size()) + " rows, Facts has " + std::to_string(declared.size()) + " fields");
    std::map<std::string, int> byStatus;
    std::map<std::string, int> byClassStatus;
    int notFilledYet = 0;
    for (Row const& r : rows)
    {
        if (!declared.count(r.field))
            fail("table row for unknown field " + r.field);
        ++byStatus[r.status];
        if (r.cls == "A" || r.cls == "yes" || r.cls == "check")
            ++byClassStatus[r.cls + "/" + r.status];
        bool const changed = Changed().count(r.field) != 0;
        if ((r.status == "skipped" || r.status == "never" || r.status == "notknown") && changed)
            fail("field " + r.field + " is " + r.status + " in the table but a scenario changed it from its default");
        if ((r.status == "filled" || r.status == "config" || r.status == "forced") && !changed)
            ++notFilledYet;
        if ((r.cls == "A" || r.cls == "yes") && (r.status == "skipped" || r.status == "never"))
            fail("field " + r.field + " (class " + r.cls + ") must be filled, config, forced or notknown");
    }
    std::printf("table: %zu fields;", rows.size());
    for (auto const& kv : byStatus)
        std::printf(" %s %d,", kv.first.c_str(), kv.second);
    std::printf("\n");
    for (auto const& kv : byClassStatus)
        std::printf("  %s: %d\n", kv.first.c_str(), kv.second);
    std::printf("filled/config/forced fields the scripted scenarios changed from their default: ");
    int changedCount = 0;
    for (Row const& r : rows)
        if ((r.status == "filled" || r.status == "config" || r.status == "forced") && Changed().count(r.field))
            ++changedCount;
    std::printf("%d; not changed from the default (core-only reads, or the value equals the default): %d\n", changedCount, notFilledYet);
    if (argc > 3 && std::string(argv[3]) == "--table")
        for (Row const& r : rows)
            if ((r.status == "filled" || r.status == "config" || r.status == "forced") && !Changed().count(r.field))
                std::printf("  not changed: %s (%s, %s)\n", r.field.c_str(), r.cls.c_str(), r.status.c_str());
    std::printf("notknown answers given by the step world:");
    for (std::string const& n : Changed())
        if (n.rfind("(notknown) ", 0) == 0)
            std::printf(" %s", n.c_str() + 11);
    std::printf("\n");

    // ---- the forcing: a conf that switches unported features on must not reach the facts ----
    {
        Facts f;
        fx::Config cfg;
        fx::ApplyConfig(f, cfg);
        f.standPullPreCc = true; f.totemFocus = true; f.auraGatedTargets = true; f.packFocusSparesTacticUnits = true;
        f.dryWalk = true; f.teleportReturnYd = 120.0f; f.reviveHoldYd = 100.0f; f.lootFfaOn = true; f.rezHold = true;
        f.botKeysForPlayers = true;
        fx::ApplyConfig(f, cfg);
        if (f.standPullPreCc || f.totemFocus || f.auraGatedTargets || f.packFocusSparesTacticUnits || f.dryWalk ||
            f.teleportReturnYd != 0.0f || f.reviveHoldYd != 0.0f || f.lootFfaOn || f.rezHold || f.botKeysForPlayers)
            fail("ApplyConfig left a forced-off feature on");
        else
            std::printf("ApplyConfig forces the unported features off: ok\n");
        fx::Config ffa;
        ffa.lootFfa = true;
        Facts on;
        fx::ApplyConfig(on, ffa);
        if (on.lootFfaOn)
            fail("ApplyConfig enabled the loot free-for-all detour on ForeverCore");
        else
            std::printf("ApplyConfig forces AiPlayerbot.DungeonRunLootFfa off: ok\n");
    }
    // ---- the loot-ahead read (Run::LootAhead): the later loot row's bags and the loot-ahead task answer ----
    {
        DungeonRun::Run run;
        run.lootAhead.ordered = true;
        run.lootAhead.order = "loot 0x1 Tanky 11885";
        Facts f;
        fx::TaskView v;
        fx::BagObs bag;
        bag.fact.name = "Tanky";
        bag.fact.guid = 1;
        bag.hasStepItem = true;
        v.bags.push_back(bag);
        v.taskCarrierKey = 1;
        v.reply = 2;
        v.replyText = "invalid-target: The object is gone.";
        v.lootAheadCorpse.turn = "Healy";
        v.taskOrder = "loot 0x1 Tanky 11885";
        fx::ReadLootAheadFacts(f, run, "Tanky", v);
        if (!f.lootAheadRead || !f.lootAheadItemHeld || f.lootAheadHolder != "Tanky" ||
            f.lootAheadCarrier != "Tanky" || f.lootAheadTurn != "Healy" || f.lootAheadReply != 2 ||
            f.lootAheadText.find("gone") == std::string::npos)
            fail("the loot-ahead read did not copy the bags, carrier, turn holder and task answer");
        else
            std::printf("loot-ahead read copies the bags, carrier, turn holder and task answer: ok\n");
        // The answer of another task order is not the loot-ahead's.
        Facts other;
        fx::TaskView stale = v;
        stale.taskOrder = "loot 0x2 Tanky 7741";
        fx::ReadLootAheadFacts(other, run, "Tanky", stale);
        if (other.lootAheadReply != 0)
            fail("a different task order's answer was read as the loot-ahead's");
        else
            std::printf("loot-ahead ignores another task order's answer: ok\n");
        // ... and the loot-ahead answer is not read as the current step's task answer either.
        DungeonRun::Run current = run;
        ai::PlanStep lootStep;
        lootStep.kind = ai::PlanStepKind::Loot;
        lootStep.entry = 9956;
        lootStep.item = 11885;
        Facts stepFacts;
        fx::ReadTaskFacts(stepFacts, current, lootStep, "Tanky", v);
        if (stepFacts.taskReply != 0)
            fail("the loot-ahead answer was read as the current step's answer");
        else
            std::printf("loot-ahead answer is kept out of the current step's taskReply: ok\n");
        // Cancelled host task (taskCarrierKey 0) or departed carrier sets lootAheadLost.
        Facts cancelled;
        fx::TaskView tvCancel = v;
        tvCancel.reply = 0;
        tvCancel.taskCarrierKey = 0;
        tvCancel.taskOrder.clear();
        fx::ReadLootAheadFacts(cancelled, run, "Tanky", tvCancel);
        if (!cancelled.lootAheadLost)
            fail("cancelled loot-ahead host task did not set lootAheadLost");
        Facts departed;
        fx::TaskView tvAway = v;
        tvAway.reply = 0;
        tvAway.bags.clear();
        fx::ReadLootAheadFacts(departed, run, "Tanky", tvAway);
        if (!departed.lootAheadLost)
            fail("departed loot-ahead carrier did not set lootAheadLost");
        std::printf("loot-ahead lost order on cancel and carrier departure: ok\n");

        // After a refusal on an ordered candidate corpse, ReadTaskFacts checks the ordered GUID (and party-wide
        // candidate facts) rather than an empty transferred lootStepCorpse.
        DungeonRun::Run ref;
        ref.step = 0;
        ref.lootRefusal = "loot failed: nothing this bot may loot";
        ref.lootOrderCorpseGuid = 777;
        ref.lootStepCorpse = DungeonRun::LootStepCorpse{0, 9956, 888, 0.0f, 0.0f, 0.0f};
        Facts rf;
        rf.lootCandsRead = true;
        DungeonRun::LootCandFact orderedCand;
        orderedCand.guid = 777;
        orderedCand.lootable = true;
        orderedCand.hasItem = true;
        DungeonRun::LootCandFact emptyTransferred;
        emptyTransferred.guid = 888;
        emptyTransferred.lootable = false;
        emptyTransferred.hasItem = false;
        rf.lootCands = {orderedCand, emptyTransferred};
        fx::TaskView rtv;
        fx::BagObs b1, b2;
        b1.fact.name = "Tanky"; b1.fact.guid = 1;
        b2.fact.name = "Healy"; b2.fact.guid = 2;
        rtv.bags = {b1, b2};
        rtv.corpse.checked = true;
        rtv.corpse.hasItem = true;
        rtv.corpse.turn = "Healy";
        fx::ReadTaskFacts(rf, ref, lootStep, "Tanky", rtv);
        if (!rf.corpseChecked || !rf.corpseHasItem || rf.lootTurn != "Healy")
            fail("ReadTaskFacts did not check the refused ordered corpse and its turn");
        // Verify Differs handles serializable lootAheadPackRows.
        Facts packFacts;
        packFacts.lootAheadPackRowsRead = true;
        DungeonRun::LootAheadPackUnit packUnit;
        packUnit.leg = 8; packUnit.seq = 39; packUnit.entry = 8901; packUnit.alive = true;
        packFacts.lootAheadPackRows.push_back(packUnit);
        NoteChanged(packFacts);
    }
    // ---- handles ----
    {
        fx::HandleTable<std::uint64_t> t;
        std::uint64_t a = t.Handle(11, 0), b = t.Handle(22, 0), a2 = t.Handle(11, 5);
        std::uint64_t back = 0;
        bool ok = a == a2 && a != b && a != 0 && t.Resolve(a, back) && back == 11 && !t.Resolve(999, back);
        // fill to the cap: the table never grows past it and a handle is never reused
        for (std::uint64_t k = 100; k < 100 + fx::kHandleCap + 50; ++k)
            t.Handle(k, std::uint32_t(k));
        ok = ok && t.Size() <= fx::kHandleCap && t.Issued() > fx::kHandleCap;
        if (!ok)
            fail("handle table");
        else
            std::printf("handle table: stable, resolves back, capped at %zu: ok\n", fx::kHandleCap);
    }
    // ---- an absent member counts dead and far ----
    {
        Facts f;
        std::vector<fx::PartyEntry> party(3);
        party[0].name = "A"; party[0].present = true; party[0].alive = true; party[0].isLead = true; party[0].fact.name = "A";
        party[1].name = "B"; party[1].present = false;
        party[2].name = "C"; party[2].present = true; party[2].alive = false;
        fx::RollUpParty(f, party);
        if (!(f.total == 3 && f.alive == 1 && f.dead == 2 && f.maxMemberYd >= 1000.0f && f.deadNames.size() == 2 && f.members.size() == 1))
            fail("absent member roll-up");
        else
            std::printf("absent member counts dead and 1000 yd away: ok\n");
    }
    // ---- a released member (a ghost) is counted apart from the dead (the full wipe's return waits for its run back)
    {
        Facts f;
        std::vector<fx::PartyEntry> party(3);
        party[0].name = "A"; party[0].present = true; party[0].alive = true; party[0].isLead = true; party[0].fact.name = "A";
        party[1].name = "B"; party[1].present = true; party[1].alive = false; party[1].ghost = true;
        party[2].name = "C"; party[2].present = true; party[2].alive = false;
        fx::RollUpParty(f, party);
        if (!(f.total == 3 && f.alive == 1 && f.dead == 2 && f.ghosts == 1 && f.ghostNames == std::vector<std::string>{"B"}))
            fail("ghost roll-up");
        else
            std::printf("a released member counts as a ghost of the dead: ok\n");
    }
    // ---- #968 r2: the party's resurrector is a known spell, not a class (RunRezzerCounts, RollUpParty's Facts::rezzer)
    {
        bool ok = !fx::RunRezzerCounts(false, false, true)   // a paladin or shaman under 12: no Redemption / Ancestral Spirit yet
            && fx::RunRezzerCounts(true, false, false)      // a priest who knows Resurrection
            && fx::RunRezzerCounts(false, true, true)       // a druid with a Rebirth ready under the rez hold
            && !fx::RunRezzerCounts(false, true, false);    // ... but not without the rez hold
        Facts f;
        std::vector<fx::PartyEntry> party(2);
        party[0].name = "A"; party[0].present = true; party[0].alive = true; party[0].isLead = true; party[0].fact.name = "A";
        party[1].name = "P"; party[1].present = true; party[1].alive = true; party[1].fact.name = "P";
        party[1].canResurrect = fx::RunRezzerCounts(false, false, true);
        fx::RollUpParty(f, party);
        ok = ok && !f.rezzer;
        Facts g;
        party[1].canResurrect = fx::RunRezzerCounts(false, true, true);
        fx::RollUpParty(g, party);
        ok = ok && g.rezzer && g.rezzerAlive;
        // #968 r5: a resurrector in combat is no quiet rezzer but is alive (Facts::rezzerAlive, NearWipeLeadLost).
        Facts h;
        party[1].inCombat = true;
        fx::RollUpParty(h, party);
        ok = ok && !h.rezzer && h.rezzerAlive;
        if (!ok)
            fail("resurrector by known spell");
        else
            std::printf("a resurrector counts by its known spell (Rebirth under the rez hold): ok\n");
    }
    std::printf("%s\n", failures ? "RESULT: FAIL" : "RESULT: PASS");
    return failures ? 1 : 0;
}
