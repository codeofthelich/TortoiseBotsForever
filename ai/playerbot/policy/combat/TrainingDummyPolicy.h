#pragma once

// TrainingDummyPolicy - pure rules for the training dummies bots must leave alone.
//
// A dummy is a stationary target that never dies (or takes a very long time to): a bot that picks one on its own
// stands in a capital and hits it for good. The rule is simple: bots never pick a dummy as an attacker, a target
// or a grind target by themselves; it is attacked only on an explicit order (a GM or commander `attack`, or the
// bench's spell trial, which orders its bot onto a dummy it summoned).
//
// What a dummy is on Forever (read-only DB check on a test box, creature_template + creature):
//   176443 "Dummy"                  Stormwind gate, Orgrimmar, Eastern Kingdoms / Kalimdor; unit_flags 0, attackable
//   177469 "Boss Dummy"             Stormwind (and Kalimdor); unit_flags 0, attackable
//   5652   "Practice Dummy"         Undercity; unit_flags IMMUNE_TO_PC (256), SmartAI, idle movement
//   4952   "Theramore Combat Dummy" Dustwallow; script npc_training_dummy
//   16211  "Naxxramas Combat Dummy" Naxxramas
// Every spawn has MovementType 0 (idle) and no movement template. The old list held 190013-190015 (cmangos) and
// 50514-50516 (Turtle); on Forever those are Ruby Dragon Egg, Initiate Radiya, Ohn Meluun, Demolitions Tester,
// Garon Grey and Gilnean Refugee, ordinary retail NPCs, so they are no dummies here and are gone.
//
// Unit* glue lives in AttackersValue.cpp (IsTrainingDummyUnit, IgnoreTarget); everything here is plain data so it is
// tested on its own (tools/test_training_dummy_policy.cpp).

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace ai
{
    // Creature entries that are dummies whatever their name or movement says.
    inline constexpr uint32_t kTrainingDummyEntries[] = { 176443, 177469, 5652, 4952, 16211 };

    inline bool TrainingDummyListed(uint32_t entry)
    {
        for (uint32_t const listed : kTrainingDummyEntries)
            if (listed == entry)
                return true;
        return false;
    }

    // True when `name` holds `needle`, ignoring ASCII case.
    inline bool TrainingDummyNameHas(std::string_view name, std::string_view needle)
    {
        if (needle.empty() || name.size() < needle.size())
            return false;
        for (size_t start = 0; start + needle.size() <= name.size(); ++start)
        {
            size_t i = 0;
            for (; i < needle.size(); ++i)
            {
                char a = name[start + i];
                char b = needle[i];
                if (a >= 'A' && a <= 'Z')
                    a = char(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z')
                    b = char(b - 'A' + 'a');
                if (a != b)
                    break;
            }
            if (i == needle.size())
                return true;
        }
        return false;
    }

    // The template name says "dummy" in one of the three trainer spellings.
    inline bool TrainingDummyNameMatches(std::string_view name)
    {
        return TrainingDummyNameHas(name, "Training Dummy") || TrainingDummyNameHas(name, "Target Dummy") ||
            TrainingDummyNameHas(name, "Boss Dummy");
    }

    // A creature is a training dummy when its entry is listed, or when its name says so AND it cannot move
    // (`immobile`: stationary by default movement, rooted). A named creature that walks is a mob.
    inline bool IsTrainingDummy(uint32_t entry, std::string_view name, bool immobile)
    {
        if (TrainingDummyListed(entry))
            return true;
        return immobile && TrainingDummyNameMatches(name);
    }

    // The name verdict per creature entry. Every pick path asks "is this a dummy?" for every unit every tick, and most
    // units are no dummy, so the three case-insensitive scans run once per entry and the answer is kept (a template's
    // name does not change while the server runs). Thread-safe: the world and bot threads may ask at once.
    class TrainingDummyNameCache
    {
    public:
        // `nameOf` is called only on a miss, with the cache's lock held.
        template <class NameFn>
        bool Matches(uint32_t entry, NameFn&& nameOf)
        {
            std::lock_guard<std::mutex> guard(m_lock);
            auto const hit = m_verdicts.find(entry);
            if (hit != m_verdicts.end())
                return hit->second;
            bool const verdict = TrainingDummyNameMatches(std::string_view(nameOf()));
            ++m_scans;
            m_verdicts.emplace(entry, verdict);
            return verdict;
        }

        // How many name scans this cache has run (one per distinct entry asked).
        size_t Scans() const
        {
            std::lock_guard<std::mutex> guard(m_lock);
            return m_scans;
        }

    private:
        mutable std::mutex m_lock;
        std::unordered_map<uint32_t, bool> m_verdicts;
        size_t m_scans = 0;
    };

    // The shared cache the engine glue uses.
    inline TrainingDummyNameCache& TrainingDummyNames()
    {
        static TrainingDummyNameCache cache;
        return cache;
    }

    // The cheap form of IsTrainingDummy for the pick paths, same answer: the entry list first, then the cached name
    // verdict, and `immobileOf` (the movement facts) only for a creature whose name says dummy.
    template <class NameFn, class ImmobileFn>
    bool IsTrainingDummyCached(TrainingDummyNameCache& cache, uint32_t entry, NameFn&& nameOf, ImmobileFn&& immobileOf)
    {
        if (TrainingDummyListed(entry))
            return true;
        if (!cache.Matches(entry, nameOf))
            return false;
        return immobileOf();
    }

    // True when bots must pass over this unit on their own: a dummy nobody ordered them onto. `orderedTarget` is
    // the bot's explicit attack target (set by every attack order, AttackAction.cpp CommitExplicitAttackTarget).
    inline bool IgnoreTrainingDummy(bool isDummy, bool orderedTarget)
    {
        return isDummy && !orderedTarget;
    }

    // True when an ordered training dummy must not be abandoned by combat-stuck / no-damage / reach give-up rules
    // (a dummy is unkillable on purpose during a GM attack order or `.tb arena ... dummy` bench trial).
    inline bool ExemptOrderedTrainingDummyFromGiveUp(bool isDummy, bool orderedTarget)
    {
        return isDummy && orderedTarget;
    }
}
