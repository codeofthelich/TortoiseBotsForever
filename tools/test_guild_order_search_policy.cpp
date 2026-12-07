// Standalone test for runtime/GuildOrderSearchPolicy.h: smart guild-order
// search matching and ranking.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra -pedantic tools/test_guild_order_search_policy.cpp -o /tmp/test_guild_order_search_policy
//   /tmp/test_guild_order_search_policy
#include "../runtime/GuildOrderSearchPolicy.h"

#include <algorithm>
#include <cstdio>
#include <string>

using namespace TortoiseBots::GuildOrders;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static bool Matches(char const* name, char const* query)
{
    return SearchNameMatches(name, SplitQueryWords(query));
}

int main()
{
    CHECK(SplitQueryWords("").empty());
    CHECK(SplitQueryWords("   ").empty());
    std::vector<std::string> words = SplitQueryWords("  heavy   leather ");
    CHECK(words.size() == 2 && words[0] == "heavy" && words[1] == "leather");
    CHECK(NormalizeQueryWords(words) == "heavy leather");
    CHECK(NormalizeQueryWords(SplitQueryWords("")) == "");
    CHECK(Matches("heavy leather", "leather heavy"));
    CHECK(Matches("heavy leather", "heavy"));
    CHECK(Matches("heavy leather", "leather"));
    CHECK(!Matches("heavy leather", "leather light"));
    CHECK(!Matches("heavy leather", "heavy hide"));
    CHECK(Matches("rough heavy leather scraps", "heavy leather"));
    CHECK(Matches("iron ore", "iron"));
    CHECK(!Matches("iron ore", "iron copper"));

    CHECK(SearchNameRank("heavy leather", "heavy leather") == 0);
    CHECK(SearchNameRank("heavy", "heavy leather") != 0);
    // Name start beats word start beats contains.
    CHECK(SearchNameRank("heavy leather scraps", "heavy") == 1);
    CHECK(SearchNameRank("rough heavy leather", "heavy") == 2);
    CHECK(SearchNameRank("leather", "eather") == 3);
    CHECK(SearchNameRank("rough heavy leather", "heavy l") == 2);
    CHECK(SearchNameRank("heavy leather", "leather heavy") == 3);
    // Extra spaces rank exact: the needle is the normalized words.
    CHECK(SearchNameRank("heavy leather", NormalizeQueryWords(SplitQueryWords("heavy   leather"))) == 0);
    // Per-type filters: Rocket Boots (crafted gear) are Buy/Craft only,
    // random-drop gear and recipes show nowhere.
    OrderItemFacts const ore{ true, false, SourceOre };
    OrderItemFacts const droppedMaterial{ true, false, SourceDrop };
    OrderItemFacts const craftedGear{ false, true, SourceDrop };
    OrderItemFacts const craftedMaterial{ true, true, 0 };
    OrderItemFacts const randomDropGear{ false, false, SourceDrop };
    OrderItemFacts const fish{ false, false, SourceFish };
    CHECK(OrderSearchShows(OrderType::Farm, ore));
    CHECK(OrderSearchShows(OrderType::Farm, droppedMaterial));
    CHECK(OrderSearchShows(OrderType::Farm, fish));
    CHECK(!OrderSearchShows(OrderType::Farm, craftedGear));
    CHECK(!OrderSearchShows(OrderType::Farm, craftedMaterial));
    CHECK(!OrderSearchShows(OrderType::Farm, randomDropGear));
    CHECK(OrderSearchShows(OrderType::Craft, craftedGear));
    CHECK(OrderSearchShows(OrderType::Craft, craftedMaterial));
    CHECK(!OrderSearchShows(OrderType::Craft, ore));
    CHECK(OrderSearchShows(OrderType::Buy, craftedGear));
    CHECK(OrderSearchShows(OrderType::Buy, ore));
    CHECK(OrderSearchShows(OrderType::Buy, droppedMaterial));
    CHECK(OrderSearchShows(OrderType::Buy, fish));
    CHECK(!OrderSearchShows(OrderType::Buy, randomDropGear));
    CHECK(!OrderSearchShows(OrderType::Buy, OrderItemFacts{}));

    // Gather-skill words: "herb"/"herbs" select Herbalism nodes and
    // "ore"/"ores"/"mining" Mining nodes through the item's sources, the
    // same data the farm verdict uses. Names keep matching as before.
    OrderItemFacts const herbNode{ true, false, SourceHerb };
    OrderItemFacts const oreNode{ true, false, SourceOre };
    OrderItemFacts const oreDropNode{ true, false, SourceOre | SourceDrop };
    OrderItemFacts const skinOnly{ true, false, SourceSkin };
    CHECK(SearchWordSource("herb") == SourceHerb);
    CHECK(SearchWordSource("herbs") == SourceHerb);
    CHECK(SearchWordSource("ore") == SourceOre);
    CHECK(SearchWordSource("ores") == SourceOre);
    CHECK(SearchWordSource("mining") == SourceOre);
    CHECK(SearchWordSource("herbalism") == 0);
    CHECK(SearchWordSource("peacebloom") == 0);
    CHECK(SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("herb")));
    CHECK(SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("herbs")));
    CHECK(SearchItemMatches(oreNode, "copper ore", SplitQueryWords("ore")));
    CHECK(SearchItemMatches(oreNode, "copper ore", SplitQueryWords("ores")));
    CHECK(SearchItemMatches(oreNode, "copper ore", SplitQueryWords("mining")));
    CHECK(SearchItemMatches(oreDropNode, "tin ore", SplitQueryWords("mining")));
    CHECK(!SearchItemMatches(oreNode, "copper ore", SplitQueryWords("herb")));
    CHECK(!SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("ore")));
    CHECK(!SearchItemMatches(skinOnly, "light leather", SplitQueryWords("ore")));
    // A source word and a name word combine; a plain word still has to match.
    CHECK(SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("herb peacebloom")));
    CHECK(SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("peacebloom herb")));
    CHECK(!SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("herb silverleaf")));
    CHECK(SearchItemMatches(oreNode, "copper ore", SplitQueryWords("copper ore")));
    // Callers lower the query first, so word matching is lowercase-only.
    CHECK(!SearchItemMatches(herbNode, "peacebloom", SplitQueryWords("Herb")));

    // Name hits rank by name position; a hit carried only by its source
    // ranks after every name match, and skill-usable rows stay ahead of it.
    CHECK(SearchItemRank("peacebloom", "herb", SplitQueryWords("herb")) == kSearchSourceRank);
    CHECK(SearchItemRank("herb seeds", "herb", SplitQueryWords("herb")) == 1);
    CHECK(SearchItemRank("herb seeds", "herbs", SplitQueryWords("herbs")) == kSearchSourceRank);
    std::vector<SearchOrderRow> herbOrder = {
        {kSearchSourceRank, "Peacebloom", true},
        {1, "Herb Seeds", false},
    };
    std::sort(herbOrder.begin(), herbOrder.end(), SearchOrderLess);
    CHECK(herbOrder[0].name == "Peacebloom");
    CHECK(herbOrder[1].name == "Herb Seeds");

    // Usable-first ordering for the per-bot cut: known recipes outrank
    // better-ranking unknown ones, keeping rank then A-Z inside each group.
    std::vector<SearchOrderRow> order = {
        {2, "Minor Healing Potion", false},
        {3, "Greater Healing Potion", true},
        {2, "Lesser Healing Potion", true},
    };
    std::sort(order.begin(), order.end(), SearchOrderLess);
    CHECK(order[0].name == "Lesser Healing Potion");
    CHECK(order[1].name == "Greater Healing Potion");
    CHECK(order[2].name == "Minor Healing Potion");

    if (failures == 0)
        std::printf("test_guild_order_search_policy ok\n");
    return failures ? 1 : 0;
}
