#pragma once
// The run's crowd-control table (CcFamily, kRunCc, CcFits and the creature-type bits), split out of
// runtime/DungeonRunPolicy.h so that host/TbTacticsPure.h does not include the whole run leader.
// Moved unchanged; the names stay in TortoiseBots::DungeonRun.

#include <cstdint>
#include <string>

#include "CcOrderFamily.h"

namespace TortoiseBots {
namespace DungeonRun {

// The mage's Polymorph (all ranks and forms): the aura the run waits for after
// a `cc moon`, and the spell a mage must know to be the run's crowd control.
constexpr std::uint32_t kPolymorphSpells[] = {118, 12824, 12825, 12826, 28270, 28271, 28272};
// Issue #1159: the other classes' run crowd control (all ranks), known by the
// bot (MemberFact::cc) and read as an aura on the unit (UnitFact::polymorphed).
constexpr std::uint32_t kShackleUndeadSpells[] = {9484, 9485, 10955};
constexpr std::uint32_t kBanishSpells[] = {710, 18647};
constexpr std::uint32_t kSapSpells[] = {6770, 2070, 11297};

// The core's creature types (CreatureType, SharedDefines.h).
constexpr std::uint32_t kCreatureBeast = 1;
constexpr std::uint32_t kCreatureDragonkin = 2;
constexpr std::uint32_t kCreatureDemon = 3;
constexpr std::uint32_t kCreatureElemental = 4;
constexpr std::uint32_t kCreatureUndead = 6;
constexpr std::uint32_t kCreatureHumanoid = 7;
constexpr std::uint32_t kCreatureCritter = 8;
constexpr std::uint32_t kCreatureMechanical = 9;
// A totem (the Brain Wash Totem 15112, the Powerful Healing Ward 14987): a 1-2 s kill, never a guard's target.
constexpr std::uint32_t kCreatureTotem = 11;
// The read around an engaged boss for its kill_first totems: a Brain Wash Totem lands about 5 yd from Jin'do, and a boss
// never summons one across the room. Bounded, because the read runs once a second.
constexpr float kKillFirstTotemGridYd = 25.0f;
constexpr std::uint32_t CreatureBit(std::uint32_t type) { return type ? 1u << type : 0u; }

// The run's crowd-control spells, in the order of their reliability: the bot
// for a unit is the free one whose spell comes first here. Tier A holds a unit
// through the fight, S is short (Repentance: 6 s, a patroller tool), R is the
// risky fear (the mob runs; only with AiPlayerbot.DungeonRunAutoCcRisky and
// room to run). `autoOnly` marks the families the automatic crowd control
// (Facts::autoCc) uses: with the key off they are never picked, so the order
// and the marks stay the plan's four. Gouge, Turn Undead, Wyvern Sting, Blind,
// Entangling Roots, Hammer of Justice and the mage Sleep are not here: no bot
// action fires on a run mark for them (or, a root, the caster keeps casting).
enum class CcFamily : std::uint8_t
{
    None = 0,
    Polymorph,
    Shackle,
    Banish,
    Sap,
    Hibernate,
    FreezingTrap,
    Seduction,
    Repentance,
    Fear,
    ScareBeast
};
constexpr std::uint32_t CcBit(CcFamily family) { return 1u << static_cast<unsigned>(family); }

// Every rank of each family, as the class knows it (MemberFact::cc) and as its
// aura shows on the unit (UnitFact::polymorphed). Seduction is the succubus'
// pet spell and is read off MemberFact::succubus instead.
constexpr std::uint32_t kHibernateSpells[] = {2637, 18657, 18658};
constexpr std::uint32_t kFreezingTrapSpells[] = {1499, 14310, 14311, 27753};
constexpr std::uint32_t kFreezingTrapAuras[] = {3355, 14308, 14309};
constexpr std::uint32_t kSeductionSpells[] = {6358};
constexpr std::uint32_t kRepentanceSpells[] = {20066, 51557, 51558};
constexpr std::uint32_t kFearSpells[] = {5782, 6213, 6215};
constexpr std::uint32_t kScareBeastSpells[] = {1513, 14326, 14327};

struct RunCcSpell
{
    enum class Tier : std::uint8_t { A, S, R };
    CcFamily family;
    const char* spell;   // for the note
    const char* held;    // "<entry> is <held>" once its aura shows
    std::uint32_t types; // CreatureBit of each creature type it works on
    bool prePull;        // only on a unit out of combat, by a bot out of combat, before the pull (Sap)
    Tier tier;
    bool autoOnly;       // only with Facts::autoCc: the four plan families stay byte-identical key off
    // The automatic crowd control may pick it. Freezing Trap never: a trap
    // freezes only a mob that walks over it, and a joiner chewing a healer does
    // not (ZG walk 32: 54 in-fight trap orders, none landed, each one a spent
    // mark and a spent 2 s gap). The class's own trap row still fires on a mark
    // a player or the plan put on a unit.
    bool autoPick;       // false: never an automatic pick
};
constexpr RunCcSpell kRunCc[] = {
    {CcFamily::Polymorph, "Polymorph", "polymorphed",
        CreatureBit(kCreatureHumanoid) | CreatureBit(kCreatureBeast) | CreatureBit(kCreatureCritter), false,
        RunCcSpell::Tier::A, false, true},
    {CcFamily::Shackle, "Shackle Undead", "shackled", CreatureBit(kCreatureUndead), false, RunCcSpell::Tier::A, false,
        true},
    {CcFamily::Banish, "Banish", "banished", CreatureBit(kCreatureDemon) | CreatureBit(kCreatureElemental), false,
        RunCcSpell::Tier::A, false, true},
    {CcFamily::Hibernate, "Hibernate", "hibernating",
        CreatureBit(kCreatureBeast) | CreatureBit(kCreatureDragonkin), false, RunCcSpell::Tier::A, true, true},
    {CcFamily::Seduction, "Seduction", "seduced", CreatureBit(kCreatureHumanoid), false, RunCcSpell::Tier::A, true,
        true},
    {CcFamily::FreezingTrap, "Freezing Trap", "frozen", 0xFFFFu, false, RunCcSpell::Tier::A, true, false},
    {CcFamily::Sap, "Sap", "sapped", CreatureBit(kCreatureHumanoid), true, RunCcSpell::Tier::A, false, true},
    {CcFamily::Repentance, "Repentance", "repenting", 0xFFFFu, false, RunCcSpell::Tier::S, true, true},
    {CcFamily::ScareBeast, "Scare Beast", "feared", CreatureBit(kCreatureBeast), false, RunCcSpell::Tier::R, true,
        true},
    {CcFamily::Fear, "Fear", "feared", 0xFFFFu, false, RunCcSpell::Tier::R, true, true},
};

inline const RunCcSpell* RunCcOf(CcFamily family)
{
    for (const RunCcSpell& c : kRunCc)
        if (c.family == family)
            return &c;
    return nullptr;
}

// The family token an automatic cc order carries (CcOrderFamily.h). None (a
// plan pick, a hand-written order) is no token at all.
inline std::string CcFamilyToken(CcFamily family)
{
    const RunCcSpell* const c = RunCcOf(family);
    return c ? CcFamilyTokenNorm(c->spell) : std::string();
}

// Whether `family` works on a unit of `creatureType`. An unread type (0) is
// Polymorph's only: the run's crowd control before the table.
inline bool CcFits(CcFamily family, std::uint32_t creatureType)
{
    if (!creatureType)
        return family == CcFamily::Polymorph;
    const RunCcSpell* c = RunCcOf(family);
    return c && (c->types & CreatureBit(creatureType));
}

inline int RunCcTierRank(RunCcSpell::Tier tier)
{
    return tier == RunCcSpell::Tier::A ? 0 : tier == RunCcSpell::Tier::S ? 1 : 2;
}

} // namespace DungeonRun
} // namespace TortoiseBots
