#include "../ai/playerbot/MovementModePolicy.h"
#include <algorithm>
#include <string>
#include <vector>

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::DefaultFollowIsWander;
using ai::IsMovementModeStrategy;
using ai::NeedsDefaultMovementMode;
using ai::SightHoldPersistable;
using ai::StoredStrategyRows;

// True when a stored "+a,+b,..." strategy row holds a movement mode.
static bool RowHasMovementMode(std::string const& row)
{
    std::stringstream in(row);
    std::string entry;
    while (std::getline(in, entry, ','))
    {
        if (!entry.empty() && entry[0] == '+' && IsMovementModeStrategy(entry.substr(1)))
            return true;
    }
    return false;
}

int main()
{
    std::cout << "Starting TortoiseBots movement-mode policy tests...\n";

    // The six owner-controlled modes, and nothing else.
    for (char const* mode : { "follow", "stay", "wander", "guard", "free", "passive" })
        CHECK(IsMovementModeStrategy(mode));
    for (char const* other : { "follow jump", "grind", "rpg", "tank assist", "", "Follow" })
        CHECK(!IsMovementModeStrategy(other));
    std::cout << "  [PASS] movement modes recognised\n";

    // A strategy list that names a movement mode (an added one, a removed one, with or without the +/- or spaces) is a movement
    // decision: `.bot co +stay` must end a run's claim on the bot's stay (#846). Any other list is not.
    for (char const* list : { "+stay", "-stay", "~stay", "stay", "+follow,-stay", " +stay , -passive", "+wander", "+guard", "+free", "+passive" })
        CHECK(ai::StrategyListNamesMovementMode(list));
    for (char const* list : { "", "+grind", "+dps assist,+loot", "+follow jump", "+collision,-stay put", "tank assist" })
        CHECK(!ai::StrategyListNamesMovementMode(list));
    std::cout << "  [PASS] a strategy list names a movement mode, whatever its sign\n";

    // Stored non-combat rows read back from a live server (build 11): the
    // rogue that was never told to stay kept follow; the tank lost every
    // default but the snapshot baseline, the mage kept its kit minus any mode.
    CHECK(RowHasMovementMode("+boost,+buff,+collision,+default,+dps assist,+follow,+follow jump,+food,+group,+loot"));
    CHECK(!RowHasMovementMode("+chat,+delayed roll,+loot,+protection,+protection pve,+quest"));
    CHECK(!RowHasMovementMode("+boost,+buff,+collision,+default,+dps assist,+follow jump,+food,+frost,+group,+loot"));
    CHECK(RowHasMovementMode("+chat,+loot,+stay"));
    std::cout << "  [PASS] stored rows with and without a movement mode\n";

    // A half-written snapshot (Save queues its rows asynchronously; a rebuild
    // right after it reads them synchronously): the combat row is there, the
    // non-combat row not yet. Only the combat engine may be replaced.
    {
        StoredStrategyRows rows;
        for (char const* key : { "value", "value", "co" })
            rows.Note(key);
        CHECK(rows.Any());
        CHECK(rows.combat);
        CHECK(!rows.nonCombat);
        CHECK(!rows.dead);
        CHECK(!rows.reaction);
    }
    // A complete snapshot notes all four rows. Load clears and replays co and
    // nc; dead and react are replayed on top of the fresh defaults.
    {
        StoredStrategyRows rows;
        for (char const* key : { "value", "co", "nc", "dead", "react" })
            rows.Note(key);
        CHECK(rows.combat && rows.nonCombat && rows.dead && rows.reaction);
    }
    // A value-only preset replaces none.
    {
        StoredStrategyRows rows;
        rows.Note("value");
        rows.Note(nullptr);
        CHECK(!rows.Any());
    }
    std::cout << "  [PASS] snapshot rows decide engine by engine\n";

    // A rebuild gives a player's bot its default mode only when it has none.
    CHECK(NeedsDefaultMovementMode(false, true, false));
    CHECK(!NeedsDefaultMovementMode(false, true, true));   // a stay the player placed survives
    CHECK(!NeedsDefaultMovementMode(false, false, false)); // pool bots keep their own rules
    CHECK(!NeedsDefaultMovementMode(true, true, false));   // battlegrounds run their own kit
    std::cout << "  [PASS] rebuild restores a missing movement mode\n";

    // The factory's default follow mode: wander only for a bot nobody really
    // plays, and only while the owner's key is on.
    CHECK(DefaultFollowIsWander(false, false, false, true));
    CHECK(!DefaultFollowIsWander(false, false, false, false));
    CHECK(!DefaultFollowIsWander(true, false, false, true));   // a real player's companion follows tightly
    CHECK(!DefaultFollowIsWander(false, true, false, true));   // a hire follows tightly
    CHECK(!DefaultFollowIsWander(false, false, true, true));   // battlegrounds install neither mode
    CHECK(!DefaultFollowIsWander(true, true, true, true));
    std::cout << "  [PASS] wander is the default only for a masterless non-hire outside a battleground\n";

    // #1248: a run's temporary sight-pull hold is never part of a stored snapshot. Table over every engine list the hold can be on: (list, stay installed,
    // hold on, replaced mode) -> the list the store may keep. No row keeps the hold's stay, and the mode the hold replaced is written in its place.
    {
        struct Row { std::vector<std::string> in; bool stayInstalled; bool holdOn; std::vector<std::string> taken; std::vector<std::string> out; };
        std::vector<Row> const table = {
            { { "chat", "stay", "loot" }, true, true, { "follow" }, { "chat", "loot", "follow" } },        // installed: the stay goes, follow comes back
            { { "chat", "stay", "loot" }, true, true, {}, { "chat", "loot" } },                           // took nothing: nothing written
            { { "chat", "stay" }, true, true, { "stay" }, { "chat", "stay" } },                           // the bot's own stay is what it took: kept
            { { "chat", "loot" }, false, true, { "follow" }, { "chat", "loot", "follow" } },              // owed (its stay already off, no mode yet): follow is owed
            { { "chat", "wander" }, false, true, { "follow" }, { "chat", "wander" } },                    // a mode the bot has meanwhile is its own
            { { "chat", "stay" }, false, false, { "follow" }, { "chat", "stay" } },                       // no hold on the bot: a player's stay is saved as it is
            { { "chat", "stay", "wander" }, true, true, { "follow" }, { "chat", "wander" } },             // another mode in the list stays the bot's
            { { "chat", "stay" }, true, true, { "follow", "passive" }, { "chat", "follow", "passive" } }, // every mode it took, in the engine it took it from
            { { "chat", "stay" }, true, true, {}, { "chat" } },                                           // the engine it took nothing from (a combat-only stay's bot): none added
        };
        for (Row const& row : table)
        {
            std::vector<std::string> names = row.in;
            SightHoldPersistable(names, row.stayInstalled, row.holdOn, row.taken);
            CHECK(names == row.out);
            if (row.holdOn && row.stayInstalled && std::find(row.taken.begin(), row.taken.end(), "stay") == row.taken.end())
                CHECK(std::find(names.begin(), names.end(), "stay") == names.end());
        }
    }
    std::cout << "  [PASS] a snapshot never keeps the sight hold's stay\n";

    std::cout << "All TortoiseBots movement-mode policy tests passed.\n";
    return 0;
}
