// Standalone regression test for the "Cast" row counting (AiPlayerbot.CastEvents): casts of one bot fold into a
// count per spell, rank, target kind and combat state, a window closes on a cast or a tick once it is old enough,
// and the count of keys and rows stays bounded.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_cast_event_policy.cpp -o /tmp/test_cast_event_policy
//   /tmp/test_cast_event_policy

#include "../ai/playerbot/CastEventPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::fprintf(stderr, "Assertion failed at line %d: %s\n", __LINE__, #x); \
        std::exit(1); \
    } \
} while (0)

using namespace ai::castevent;

namespace
{
CastWho const kWho{0};
auto const kDps = [] { return CastLabels{}; };

CastKey Key(uint32_t spell, uint8_t rank = 1, TargetKind target = TargetKind::Enemy, bool combat = true)
{
    CastKey key;
    key.spellId = spell;
    key.rank = rank;
    key.target = target;
    key.inCombat = combat;
    return key;
}

uint32_t CountOf(std::vector<CastRow> const& rows, CastKey const& key)
{
    for (CastRow const& row : rows)
        if (!(row.key < key) && !(key < row.key))
            return row.count;
    return 0;
}
}

int main()
{
    // A burst of casts inside one window is one row per key, not one row per cast.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        for (int i = 0; i < 40; ++i)
            tally.Note(Key(116), kWho, 1000 + i / 4, 60, closed, kDps);
        for (int i = 0; i < 5; ++i)
            tally.Note(Key(133), kWho, 1000 + i, 60, closed, kDps);
        CHECK(closed.empty());
        CHECK(tally.Keys() == 2);
        tally.Tick(1059, 60, closed);
        CHECK(closed.empty());  // 59 s into the window: still open
        tally.Tick(1060, 60, closed);
        CHECK(closed.size() == 2);
        CHECK(CountOf(closed, Key(116)) == 40);
        CHECK(CountOf(closed, Key(133)) == 5);
        CHECK(tally.Empty());
    }

    // The same spell with another rank, target kind or combat state is its own row.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        tally.Note(Key(116, 1), kWho, 500, 60, closed, kDps);
        tally.Note(Key(116, 2), kWho, 500, 60, closed, kDps);
        tally.Note(Key(116, 2, TargetKind::Self), kWho, 500, 60, closed, kDps);
        tally.Note(Key(116, 2, TargetKind::Self, false), kWho, 500, 60, closed, kDps);
        tally.Note(Key(116, 2, TargetKind::Ground, false), kWho, 500, 60, closed, kDps);
        CHECK(tally.Keys() == 5);
    }

    // A cast after the window ran out closes it and opens the next one with that cast.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        tally.Note(Key(1), kWho, 100, 60, closed, kDps);
        tally.Note(Key(1), kWho, 130, 60, closed, kDps);
        tally.Note(Key(2), kWho, 159, 60, closed, kDps);
        CHECK(closed.empty());
        tally.Note(Key(1), kWho, 160, 60, closed, kDps);
        CHECK(closed.size() == 2);
        CHECK(CountOf(closed, Key(1)) == 2);
        CHECK(CountOf(closed, Key(2)) == 1);
        CHECK(tally.Keys() == 1);
        // The new window starts at 160, not at 100.
        closed.clear();
        tally.Tick(219, 60, closed);
        CHECK(closed.empty());
        tally.Tick(220, 60, closed);
        CHECK(CountOf(closed, Key(1)) == 1);
    }

    // A bot that stops casting still reports its last window from the tick; an empty tally does nothing.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        tally.Tick(5000, 60, closed);
        CHECK(closed.empty());
        tally.Note(Key(7), kWho, 5000, 60, closed, kDps);
        tally.Tick(5030, 60, closed);
        CHECK(closed.empty());
        tally.Tick(9999, 60, closed);
        CHECK(closed.size() == 1);
        tally.Tick(99999, 60, closed);
        CHECK(closed.size() == 1);
    }

    // A clock that stepped back does not hold the window open.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        tally.Note(Key(7), kWho, 10000, 60, closed, kDps);
        tally.Tick(9000, 60, closed);
        CHECK(closed.size() == 1);
    }

    // Row rate: a bot casting every second for ten minutes writes one row per window, whatever the cast count.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        for (uint64_t t = 0; t < 600; ++t)
            tally.Note(Key(116), kWho, 2000 + t, 60, closed, kDps);
        tally.Tick(2600, 60, closed);
        CHECK(closed.size() == 10);
        uint32_t total = 0;
        for (CastRow const& row : closed)
            total += row.count;
        CHECK(total == 600);
    }

    // The key cap bounds memory; casts past it are counted as dropped, existing keys keep counting.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        for (uint32_t spell = 1; spell <= kMaxKeysPerWindow + 10; ++spell)
            tally.Note(Key(spell), kWho, 300, 60, closed, kDps);
        CHECK(tally.Keys() == kMaxKeysPerWindow);
        CHECK(tally.Dropped() == 10);
        tally.Note(Key(1), kWho, 300, 60, closed, kDps);
        tally.Tick(400, 60, closed);
        CHECK(closed.size() == kMaxKeysPerWindow);
        CHECK(CountOf(closed, Key(1)) == 2);
    }

    // A changed forced role in the middle of a window closes it: the earlier casts keep the labels they were made with,
    // and the later ones open a new window with labels read again.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        int reads = 0;
        auto labels = [&reads] { ++reads; CastLabels l; l.role = reads == 1 ? Role::Dps : Role::Tank; l.tree = reads; return l; };
        CastWho const none{0};
        CastWho const tank{1};
        tally.Note(Key(116), none, 100, 60, closed, labels);
        tally.Note(Key(116), none, 110, 60, closed, labels);
        CHECK(reads == 1);
        tally.Note(Key(133), tank, 120, 60, closed, labels);
        CHECK(reads == 2);
        CHECK(closed.size() == 1);
        CHECK(closed[0].key.spellId == 116);
        CHECK(closed[0].count == 2);
        CHECK(closed[0].labels.role == Role::Dps);
        CHECK(closed[0].labels.tree == 1);
        closed.clear();
        tally.Tick(179, 60, closed);  // the new window opened at 120: still running
        CHECK(closed.empty());
        tally.Tick(180, 60, closed);
        CHECK(closed.size() == 1);
        CHECK(closed[0].key.spellId == 133);
        CHECK(closed[0].labels.role == Role::Tank);
        CHECK(closed[0].labels.tree == 2);
    }

    // The labels are read once per window, when it opens, and travel with the rows of that window.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        int reads = 0;
        auto healer = [&reads] { ++reads; CastLabels l; l.role = Role::Healer; l.tree = 1; return l; };
        for (int i = 0; i < 20; ++i)
            tally.Note(Key(139, 1, TargetKind::Ally), kWho, 700 + i, 60, closed, healer);
        CHECK(reads == 1);
        tally.Note(Key(139, 1, TargetKind::Ally), kWho, 760, 60, closed, healer);
        CHECK(reads == 2);
        CHECK(closed.size() == 1);
        CHECK(closed[0].labels.role == Role::Healer);
        CHECK(closed[0].labels.tree == 1);
        CHECK(closed[0].count == 20);
        CHECK(std::strcmp(RoleName(Role::Tank), "tank") == 0);
        CHECK(std::strcmp(RoleName(Role::Healer), "healer") == 0);
        CHECK(std::strcmp(RoleName(Role::Dps), "dps") == 0);
    }

    // A stance or form (no rank chain) folds like any other cast: one row per window, the target kind decides the row,
    // and a cast aimed at a game object has no unit to classify, so it folds with the ground casts.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        tally.Note(Key(2458, 0, TargetKind::Self, false), kWho, 2000, 60, closed, kDps);
        tally.Note(Key(2458, 0, TargetKind::Self, false), kWho, 2030, 60, closed, kDps);
        tally.Note(Key(2458, 0, TargetKind::Ground, false), kWho, 2040, 60, closed, kDps);
        CHECK(tally.Keys() == 2);
        tally.Tick(2060, 60, closed);
        CHECK(closed.size() == 2);
        CHECK(CountOf(closed, Key(2458, 0, TargetKind::Self, false)) == 2);
        CHECK(CountOf(closed, Key(2458, 0, TargetKind::Ground, false)) == 1);
        closed.clear();
        tally.Note(Key(2458, 0, TargetKind::Self, false), kWho, 2100, 60, closed, kDps);
        tally.Tick(2160, 60, closed);
        CHECK(closed.size() == 1);
        CHECK(CountOf(closed, Key(2458, 0, TargetKind::Self, false)) == 1);
    }

    // A destination wins over the unit the caller held; a source point is the caster; without either the unit decides.
    CHECK(ClassifyTarget(true, false, true, false, false) == TargetKind::Ground);
    CHECK(ClassifyTarget(true, false, false, false, false) == TargetKind::Ground);
    CHECK(ClassifyTarget(false, true, true, false, false) == TargetKind::Self);
    CHECK(ClassifyTarget(false, false, false, false, false) == TargetKind::Ground);
    CHECK(ClassifyTarget(false, false, true, true, true) == TargetKind::Self);
    CHECK(ClassifyTarget(false, false, true, false, true) == TargetKind::Ally);
    CHECK(ClassifyTarget(false, false, true, false, false) == TargetKind::Enemy);

    // Per-bot window length: never below the setting, at most a quarter above, spread over bots.
    {
        bool sawLonger = false;
        for (uint64_t bot = 0; bot < 200; ++bot)
        {
            uint32_t const window = WindowForBot(60, bot);
            CHECK(window >= 60 && window <= 75);
            sawLonger = sawLonger || window > 60;
        }
        CHECK(sawLonger);
        CHECK(WindowForBot(10, 7) >= 10 && WindowForBot(10, 7) <= 12);
    }

    // Drain closes the open window at once (a kit rebuild), keeps its labels, and leaves the tally empty.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        auto tank = [] { CastLabels l; l.role = Role::Tank; l.tree = 1; return l; };
        tally.Drain(closed);
        CHECK(closed.empty());
        tally.Note(Key(1), kWho, 10, 60, closed, tank);
        tally.Note(Key(1), kWho, 11, 60, closed, tank);
        tally.Drain(closed);
        CHECK(closed.size() == 1);
        CHECK(closed[0].count == 2);
        CHECK(closed[0].labels.role == Role::Tank);
        CHECK(tally.Empty());
        tally.Drain(closed);
        CHECK(closed.size() == 1);
    }

    // Clear forgets the open window without a row.
    {
        CastTally tally;
        std::vector<CastRow> closed;
        tally.Note(Key(1), kWho, 10, 60, closed, kDps);
        tally.Clear();
        tally.Tick(1000, 60, closed);
        CHECK(closed.empty());
        CHECK(tally.Empty());
    }

    // The window setting: 60 when unset, 10 at the least, an hour at the most.
    CHECK(ClampWindowSeconds(0) == 60);
    CHECK(ClampWindowSeconds(-5) == 60);
    CHECK(ClampWindowSeconds(1) == 10);
    CHECK(ClampWindowSeconds(10) == 10);
    CHECK(ClampWindowSeconds(60) == 60);
    CHECK(ClampWindowSeconds(3600) == 3600);
    CHECK(ClampWindowSeconds(100000) == 3600);

    // Names written into the row.
    CHECK(std::strcmp(TargetKindName(TargetKind::Self), "self") == 0);
    CHECK(std::strcmp(TargetKindName(TargetKind::Ally), "ally") == 0);
    CHECK(std::strcmp(TargetKindName(TargetKind::Enemy), "enemy") == 0);
    CHECK(std::strcmp(TargetKindName(TargetKind::Ground), "ground") == 0);

    // Talent tree words by class id and tree index.
    CHECK(std::strcmp(SpecWord(8, 2), "frost") == 0);
    CHECK(std::strcmp(SpecWord(7, 0), "elemental") == 0);
    CHECK(std::strcmp(SpecWord(11, 1), "feral") == 0);
    CHECK(std::strcmp(SpecWord(1, 0), "arms") == 0);
    CHECK(std::strcmp(SpecWord(5, 2), "shadow") == 0);
    CHECK(std::strcmp(SpecWord(3, 0), "beast_mastery") == 0);
    CHECK(std::strcmp(SpecWord(8, -1), "?") == 0);  // unknown tree
    CHECK(std::strcmp(SpecWord(6, 0), "?") == 0);   // no such class
    CHECK(std::strcmp(SpecWord(8, 3), "?") == 0);

    std::printf("test_cast_event_policy: all checks passed\n");
    return 0;
}
