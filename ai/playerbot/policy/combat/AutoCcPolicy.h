#pragma once

// Pure rules for automatic crowd control ("auto cc"): when the strategy is
// on by default, which loose adds are candidates, which spells fit a creature
// type, and when a healer leaves a loose add to a damage-dealing party bot.
//
// Core-free so tools/test_auto_cc_policy.cpp can compile and run it alone;
// SliceAiFactory.cpp and CcTargetValue.cpp static_assert the class and
// creature-type numbers against the core's constants.

#include <cstdint>
#include <string>
#include <vector>

#include "CcPermissionPolicy.h"

namespace ai
{
namespace autocc
{
    // Client class ids (SharedDefines.h).
    inline constexpr std::uint8_t ClassWarrior = 1;
    inline constexpr std::uint8_t ClassPaladin = 2;
    inline constexpr std::uint8_t ClassHunter = 3;
    inline constexpr std::uint8_t ClassRogue = 4;
    inline constexpr std::uint8_t ClassPriest = 5;
    inline constexpr std::uint8_t ClassShaman = 7;
    inline constexpr std::uint8_t ClassMage = 8;
    inline constexpr std::uint8_t ClassWarlock = 9;
    inline constexpr std::uint8_t ClassDruid = 11;

    // Creature types (SharedDefines.h).
    inline constexpr std::uint32_t CreatureBeast = 1;
    inline constexpr std::uint32_t CreatureDragonkin = 2;
    inline constexpr std::uint32_t CreatureDemon = 3;
    inline constexpr std::uint32_t CreatureElemental = 4;
    inline constexpr std::uint32_t CreatureUndead = 6;
    inline constexpr std::uint32_t CreatureHumanoid = 7;
    inline constexpr std::uint32_t CreatureCritter = 8;
    inline constexpr std::uint32_t CreatureMechanical = 9;

    // The strategy's default: a bot in a normal party, in the open world or a
    // 5-man dungeon, whose master is a real player or that is on a dungeon run.
    // #1296 (Sagiroth, 2026-12-18): inside dungeons Auto CC is on for every
    // party bot, player-led parties, Group Finder fills and dungeon runs alike;
    // the player's explicit "auto cc off" still wins (DecideAutoCcDefault).
    // Raids keep their free pick, and a battleground is not a party.
    inline bool AutoCcDefaultEnabled(bool hasRealPlayerMaster, bool inParty, bool raidContext,
        bool inDungeonRun, bool inBattleground)
    {
        return (hasRealPlayerMaster || inDungeonRun) && inParty && !raidContext && !inBattleground;
    }

    enum class AutoCcDefaultDecision : std::uint8_t
    {
        None = 0,
        Add,
        Remove,
    };

    // The combat-engine change the shared ApplyAutoCcDefault makes from the
    // bot's current rules and the two marker strategies. "auto cc off" is the
    // player's explicit off choice, so it wins over the default; a default
    // "auto cc" is taken back when the default no longer applies.
    inline AutoCcDefaultDecision DecideAutoCcDefault(bool defaultEnabled, bool holdsAutoCc, bool holdsAutoCcOff)
    {
        if (holdsAutoCcOff)
            return holdsAutoCc ? AutoCcDefaultDecision::Remove : AutoCcDefaultDecision::None;
        if (defaultEnabled)
            return holdsAutoCc ? AutoCcDefaultDecision::None : AutoCcDefaultDecision::Add;
        return holdsAutoCc ? AutoCcDefaultDecision::Remove : AutoCcDefaultDecision::None;
    }

    inline char const* AutoCcOnEdit() { return "-auto cc off,+auto cc"; }
    inline char const* AutoCcOffEdit() { return "-auto cc,+auto cc off"; }

    // Rewrite the auto cc tokens of a comma-separated strategy edit so an
    // explicit player choice writes the marker pair. Other tokens are kept
    // as they are; `autoCcOn` resolves a toggle against the live combat engine.
    inline std::string NormalizeAutoCcStrategyEdit(std::string const& change, bool autoCcOn)
    {
        if (change.find("auto cc") == std::string::npos)
            return change;
        std::vector<std::string> out;
        auto addUnique = [&](std::string const& token)
        {
            for (std::string const& existing : out)
                if (existing == token)
                    return;
            out.push_back(token);
        };
        std::size_t from = 0;
        while (true)
        {
            std::size_t const comma = change.find(',', from);
            std::string piece = change.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
            std::size_t first = piece.find_first_not_of(" \t");
            std::size_t last = piece.find_last_not_of(" \t");
            if (first != std::string::npos)
            {
                std::string token = piece.substr(first, last - first + 1);
                char const op = token[0];
                std::size_t nameStart = token.find_first_not_of(" \t", 1);
                std::string name = nameStart == std::string::npos ? std::string() : token.substr(nameStart);
                last = name.find_last_not_of(" \t");
                if (last != std::string::npos)
                    name = name.substr(0, last + 1);
                else
                    name.clear();
                bool const isAutoCc = name == "auto cc";
                bool const isAutoCcOff = name == "auto cc off";
                if ((isAutoCc || isAutoCcOff) && (op == '+' || op == '-' || op == '~'))
                {
                    bool const wantOn = op == '+' ? isAutoCc : (op == '-' ? isAutoCcOff : !autoCcOn);
                    if (wantOn)
                    {
                        addUnique("-auto cc off");
                        addUnique("+auto cc");
                    }
                    else
                    {
                        addUnique("-auto cc");
                        addUnique("+auto cc off");
                    }
                }
                else
                    addUnique(token);
            }
            if (comma == std::string::npos)
                break;
            from = comma + 1;
        }
        std::string result;
        for (std::string const& token : out)
        {
            if (!result.empty())
                result.push_back(',');
            result += token;
        }
        return result;
    }

    enum class Spell : std::uint8_t
    {
        None = 0,
        Polymorph,
        Hibernate,
        ShackleUndead,
        Banish,
        EntanglingRoots,
        FreezingTrap,
        Sap,
        ScareBeast,
        Repentance,
        TurnUndead,
        Fear,
        Seduction,
    };

    inline constexpr std::uint32_t SpellBit(Spell spell)
    {
        return 1u << static_cast<unsigned>(spell);
    }

    inline char const* SpellName(Spell spell)
    {
        switch (spell)
        {
            case Spell::Polymorph: return "polymorph";
            case Spell::Hibernate: return "hibernate";
            case Spell::ShackleUndead: return "shackle undead";
            case Spell::Banish: return "banish";
            case Spell::EntanglingRoots: return "entangling roots";
            case Spell::FreezingTrap: return "freezing trap";
            case Spell::Sap: return "sap";
            case Spell::ScareBeast: return "scare beast";
            case Spell::Repentance: return "repentance";
            case Spell::TurnUndead: return "turn undead";
            case Spell::Fear: return "fear";
            case Spell::Seduction: return "seduction";
            default: return "";
        }
    }

    inline Spell SpellFromName(std::string const& name)
    {
        for (Spell spell : { Spell::Polymorph, Spell::Hibernate, Spell::ShackleUndead, Spell::Banish,
                 Spell::EntanglingRoots, Spell::FreezingTrap, Spell::Sap, Spell::ScareBeast, Spell::Repentance,
                 Spell::TurnUndead, Spell::Fear, Spell::Seduction })
        {
            if (name == SpellName(spell))
                return spell;
        }
        return Spell::None;
    }

    // Which creature types the class spell can land on at all. Immunity and
    // the spell's own target checks still run in the chooser's cast probe;
    // this keeps a mage from picking an undead or a priest from picking a
    // humanoid as the automatic target.
    inline bool SpellFitsCreature(Spell spell, std::uint32_t creatureType)
    {
        switch (spell)
        {
            case Spell::Polymorph:
                return creatureType == CreatureBeast || creatureType == CreatureHumanoid ||
                    creatureType == CreatureCritter;
            case Spell::Hibernate:
                return creatureType == CreatureBeast || creatureType == CreatureDragonkin;
            case Spell::ShackleUndead:
                return creatureType == CreatureUndead;
            case Spell::Banish:
                return creatureType == CreatureDemon || creatureType == CreatureElemental;
            case Spell::EntanglingRoots:
            case Spell::FreezingTrap:
                return true;
            case Spell::Sap:
                return creatureType == CreatureHumanoid;
            case Spell::ScareBeast:
                return creatureType == CreatureBeast;
            case Spell::TurnUndead:
                return creatureType == CreatureUndead;
            case Spell::Repentance:
                return true;
            case Spell::Fear:
                return creatureType != CreatureUndead && creatureType != CreatureMechanical;
            case Spell::Seduction:
                return creatureType == CreatureHumanoid;
            default:
                return false;
        }
    }

    // Spells the automatic pick may use. Fear, Scare Beast and Turn Undead
    // send the mob running into other packs, so they stay assigned-mark only;
    // Seduction is a pet row and stays on marks too; Sap needs an out-of-combat
    // target and the automatic guard is a group fight.
    inline bool SpellAllowedForAutoCc(Spell spell, bool botInCombat)
    {
        switch (spell)
        {
            case Spell::Polymorph:
            case Spell::Hibernate:
            case Spell::ShackleUndead:
            case Spell::Banish:
            case Spell::EntanglingRoots:
            case Spell::FreezingTrap:
            case Spell::Repentance:
                return true;
            case Spell::Sap:
                return !botInCombat;
            default:
                return false;
        }
    }

    inline std::uint32_t SpellPermissionKind(Spell spell)
    {
        return CcPermissions::KindFromSpellName(SpellName(spell));
    }

    // The automatic CC spells a class can carry, from what its spell book
    // knows. `knows(name)` is the caller's spell-book read.
    template <class KnowsSpell>
    inline std::uint32_t KnownAutoCcSpells(std::uint8_t classId, KnowsSpell const& knows)
    {
        auto known = [&](Spell spell)
        {
            return knows(SpellName(spell)) ? SpellBit(spell) : 0u;
        };
        switch (classId)
        {
            case ClassMage:
                return known(Spell::Polymorph);
            case ClassPriest:
                return known(Spell::ShackleUndead);
            case ClassDruid:
                return known(Spell::Hibernate) | known(Spell::EntanglingRoots);
            case ClassWarlock:
                return known(Spell::Banish);
            case ClassHunter:
                return known(Spell::FreezingTrap);
            case ClassPaladin:
                return known(Spell::Repentance);
            case ClassRogue:
                return known(Spell::Sap);
            default:
                return 0u;
        }
    }

    // One spell against one candidate: usable in the bot's current combat
    // state, valid for the creature type, and not denied by the owner. The
    // chooser and the CC-mark hold both use this so a mark is never reserved
    // for a spell that cannot land on it (Hibernate on a humanoid, Polymorph
    // on an undead, Sap in combat, ...).
    inline bool SpellUsableForAutoCcOnCreature(Spell spell, std::uint32_t creatureType, bool botInCombat,
        std::uint32_t deniedMask = 0)
    {
        if (spell == Spell::None)
            return false;
        if (!SpellAllowedForAutoCc(spell, botInCombat))
            return false;
        if (!SpellFitsCreature(spell, creatureType))
            return false;
        std::uint32_t const kind = SpellPermissionKind(spell);
        return kind == 0 || (deniedMask & kind) == 0;
    }

    inline bool CanAutoCcCreature(std::uint32_t knownSpells, std::uint32_t creatureType, bool botInCombat,
        std::uint32_t deniedMask = 0)
    {
        for (Spell spell : { Spell::Polymorph, Spell::Hibernate, Spell::ShackleUndead, Spell::Banish,
                 Spell::EntanglingRoots, Spell::FreezingTrap, Spell::Sap, Spell::Repentance })
        {
            if (!(knownSpells & SpellBit(spell)))
                continue;
            if (!SpellUsableForAutoCcOnCreature(spell, creatureType, botInCombat, deniedMask))
                continue;
            return true;
        }
        return false;
    }

    struct PartyCcMember
    {
        bool alive = false;
        bool sameMap = false;
        bool hasCcKit = false;
        bool isHealer = false;
        bool isTank = false;
        std::uint32_t knownSpells = 0;
        std::uint32_t deniedMask = 0;
    };

    // Whether a healer leaves `creatureType` to another party bot. Only a
    // non-healer with a spell the automatic pick would really cast for this
    // creature counts: mark-only spells (fear, scare beast, turn undead,
    // seduction) and denied kinds do not. Two healers deferring to each other
    // would leave the add uncontrolled. A dead, absent, other-map or no-cc-kit
    // member does not count, nor a tank: it is busy holding the pack.
    inline bool HealerDefersToOther(bool selfIsHealer, std::vector<PartyCcMember> const& others,
        std::uint32_t creatureType, bool groupInCombat)
    {
        if (!selfIsHealer)
            return false;
        for (PartyCcMember const& member : others)
        {
            if (!member.alive || !member.sameMap || !member.hasCcKit || member.isHealer || member.isTank)
                continue;
            if (CanAutoCcCreature(member.knownSpells, creatureType, groupInCombat, member.deniedMask))
                return true;
        }
        return false;
    }

    // A mob below this health percentage is already being killed by the
    // damage dealers, so it is not worth a crowd control that could break.
    inline constexpr float AutoCcTargetHealthThresholdPct = 80.0f;

    struct AutoCcCandidateFacts
    {
        bool inWorld = false;
        bool inGroup = false;
        std::uint32_t liveEnemies = 0;
        bool victimIsGroupMember = false;
        bool victimIsGroupPet = false;
        bool victimIsTank = false;
        bool tankAttackingOrTargeting = false;
        float healthPct = 100.0f;
        bool periodicDamage = false;
        bool marked = false;
        bool alreadyCrowdControlled = false;
        bool botAlreadyCcing = false;
        bool healerDefers = false;
    };

    // The automatic candidate: an unmarked enemy in a group fight of at least
    // two live attackers, hitting (or chewing on the pet of) any group member
    // except a tank, that the tank is not attacking or targeting, healthy
    // enough that the damage dealers are not already killing it, without
    // periodic damage, not already held, and not a second target for a bot that
    // already holds one. Other group members targeting or hitting the add do
    // not block: the damage dealers leave it once the CC lands. A broken CC is
    // rejected by the same guards: once broken the mob is hurt or dotted. The
    // assigned CC mark is handled before this rule and always wins.
    inline bool IsAutoCcTarget(AutoCcCandidateFacts const& facts)
    {
        if (!facts.inWorld || !facts.inGroup)
            return false;
        if (facts.liveEnemies < 2)
            return false;
        if (!facts.victimIsGroupMember && !facts.victimIsGroupPet)
            return false;
        if (facts.victimIsTank)
            return false;
        if (facts.tankAttackingOrTargeting)
            return false;
        if (facts.healthPct < AutoCcTargetHealthThresholdPct)
            return false;
        if (facts.periodicDamage)
            return false;
        if (facts.marked)
            return false;
        if (facts.alreadyCrowdControlled)
            return false;
        if (facts.botAlreadyCcing)
            return false;
        if (facts.healerDefers)
            return false;
        return true;
    }
}
}
