// Standalone check for ai/playerbot/policy/combat/TrainingDummyPolicy.h:
//   g++ -std=c++17 -Wall -Wextra tools/test_training_dummy_policy.cpp -o /tmp/test_tdp && /tmp/test_tdp
#include "../ai/playerbot/policy/combat/TrainingDummyPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

namespace
{
// The shape of the pick: a bot may take a unit on its own only when the policy does not pass it over.
bool BotMayPickOnItsOwn(uint32_t entry, std::string_view name, bool immobile, bool ordered)
{
    return !IgnoreTrainingDummy(IsTrainingDummy(entry, name, immobile), ordered);
}
}

int main()
{
    std::cout << "Starting TortoiseBots training dummy policy tests...\n";

    // Forever's own dummies are listed, whatever the name or movement facts say.
    CHECK(IsTrainingDummy(176443, "Dummy", true));
    CHECK(IsTrainingDummy(177469, "Boss Dummy", true));
    CHECK(IsTrainingDummy(5652, "Practice Dummy", true));
    CHECK(IsTrainingDummy(4952, "Theramore Combat Dummy", true));
    CHECK(IsTrainingDummy(16211, "Naxxramas Combat Dummy", true));
    CHECK(IsTrainingDummy(176443, "", false));
    CHECK(IsTrainingDummy(5652, "anything", false));

    // The old Turtle and cmangos ids are no longer special: on Forever they are ordinary retail NPCs.
    for (uint32_t const old : { 50514u, 50515u, 50516u, 190013u, 190014u, 190015u })
    {
        CHECK(!TrainingDummyListed(old));
        CHECK(!IsTrainingDummy(old, "Demolitions Tester", true));
        CHECK(!IsTrainingDummy(old, "Garon Grey", false));
    }

    // Name match: the three spellings, any case, but only for a creature that cannot move.
    CHECK(IsTrainingDummy(999001, "Training Dummy", true));
    CHECK(IsTrainingDummy(999002, "Expert Training Dummy", true));
    CHECK(IsTrainingDummy(999003, "Target Dummy", true));
    CHECK(IsTrainingDummy(999004, "BOSS DUMMY", true));
    CHECK(IsTrainingDummy(999005, "heroic training dummy", true));
    CHECK(!IsTrainingDummy(999001, "Training Dummy", false));
    CHECK(!IsTrainingDummy(999004, "Boss Dummy", false));

    // A movable creature named "Dummy" is not a dummy, and neither is an unrelated name.
    CHECK(!IsTrainingDummy(999010, "Dummy", false));
    CHECK(!IsTrainingDummy(999010, "Dummy", true));          // "Dummy" alone is only a name match through the entry list
    CHECK(!IsTrainingDummy(999011, "Defias Thug", true));
    CHECK(!IsTrainingDummy(999012, "Training Master", true));
    CHECK(!IsTrainingDummy(999013, "Dummy Trainer", true));
    CHECK(!IsTrainingDummy(999014, "", true));
    CHECK(!TrainingDummyNameMatches("Dum"));
    CHECK(!TrainingDummyNameMatches(""));

    // Policy: a dummy is never picked without an order; an ordered one passes; a real mob is untouched.
    CHECK(!BotMayPickOnItsOwn(176443, "Dummy", true, false));
    CHECK(!BotMayPickOnItsOwn(177469, "Boss Dummy", true, false));
    CHECK(!BotMayPickOnItsOwn(5652, "Practice Dummy", true, false));
    CHECK(!BotMayPickOnItsOwn(999002, "Expert Training Dummy", true, false));
    CHECK(BotMayPickOnItsOwn(176443, "Dummy", true, true));    // the bench's explicit attack order
    CHECK(BotMayPickOnItsOwn(177469, "Boss Dummy", true, true));
    CHECK(BotMayPickOnItsOwn(999011, "Defias Thug", true, false));
    CHECK(BotMayPickOnItsOwn(999010, "Dummy", false, false));  // a walking "Dummy" is an ordinary mob
    CHECK(BotMayPickOnItsOwn(50514, "Demolitions Tester", true, false));

    // Give-up exemption applies only to an explicitly ordered training dummy.
    CHECK(ExemptOrderedTrainingDummyFromGiveUp(true, true));
    CHECK(!ExemptOrderedTrainingDummyFromGiveUp(true, false));
    CHECK(!ExemptOrderedTrainingDummyFromGiveUp(false, true));
    CHECK(!ExemptOrderedTrainingDummyFromGiveUp(false, false));

    // The cached form gives the same answers, scans a name once per entry, and reads movement only after a name hit.
    {
        TrainingDummyNameCache cache;
        int nameCalls = 0, moveCalls = 0;
        auto nameOf = [&](char const* name) { return [&nameCalls, name]() -> std::string_view { ++nameCalls; return name; }; };
        auto immobileOf = [&](bool value) { return [&moveCalls, value]() { ++moveCalls; return value; }; };

        // A listed entry needs neither the name nor the movement facts.
        CHECK(IsTrainingDummyCached(cache, 176443, nameOf("Dummy"), immobileOf(false)));
        CHECK(nameCalls == 0 && moveCalls == 0 && cache.Scans() == 0);

        // A non-dummy entry: scanned once, however often it is asked, and its movement is never read.
        for (int i = 0; i < 50; ++i)
            CHECK(!IsTrainingDummyCached(cache, 999011, nameOf("Defias Thug"), immobileOf(true)));
        CHECK(nameCalls == 1 && cache.Scans() == 1 && moveCalls == 0);

        // A name hit reads the movement facts each time, and the verdict agrees with the uncached helper.
        CHECK(IsTrainingDummyCached(cache, 999002, nameOf("Expert Training Dummy"), immobileOf(true)));
        CHECK(!IsTrainingDummyCached(cache, 999002, nameOf("Expert Training Dummy"), immobileOf(false)));
        CHECK(IsTrainingDummyCached(cache, 999002, nameOf("Expert Training Dummy"), immobileOf(true)));
        CHECK(nameCalls == 2 && cache.Scans() == 2 && moveCalls == 3);
        CHECK(IsTrainingDummy(999002, "Expert Training Dummy", true) && !IsTrainingDummy(999002, "Expert Training Dummy", false));

        // Same answers as the uncached helper over a spread of entries.
        struct Row { uint32_t entry; char const* name; bool immobile; };
        Row const rows[] = { {176443, "Dummy", false}, {5652, "Practice Dummy", true}, {1, "Boss Dummy", true}, {2, "Boss Dummy", false},
            {3, "Dummy", true}, {4, "Target Dummy", true}, {50514, "Demolitions Tester", true}, {5, "", true} };
        for (Row const& r : rows)
            CHECK(IsTrainingDummyCached(cache, r.entry, nameOf(r.name), immobileOf(r.immobile)) == IsTrainingDummy(r.entry, r.name, r.immobile));
    }

    std::cout << "All training dummy policy tests passed.\n";
    return 0;
}
