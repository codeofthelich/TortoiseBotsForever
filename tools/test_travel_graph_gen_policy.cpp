// Standalone test of ai/playerbot/policy/travel/TravelGraphGenPolicy.h: the first-boot travel graph rules.
//   g++ -std=c++17 -O1 -Wall -Wextra -D_GLIBCXX_DEBUG tools/test_travel_graph_gen_policy.cpp -o /tmp/test_travel_graph_gen_policy
//   /tmp/test_travel_graph_gen_policy
// The directed low-node pruning half also mirrors TravelNodeMap::removeLowNodes/removeNode closely enough that the old
// duplicate schedule double-frees under _GLIBCXX_DEBUG (and AddressSanitizer).
#include "../ai/playerbot/policy/travel/TravelGraphGenPolicy.h"
#include "../ai/playerbot/policy/world/PoolCompositionPolicy.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace
{
    // Minimal faithful mirror of TravelNode + TravelNodeMap::removeLowNodes / removeNode to prove under ASan / _GLIBCXX_DEBUG
    // that overlapping directed reachability components (< 5 nodes) and link-only / path-only edges are pruned without a
    // use-after-free or double delete.
    struct SimPath
    {
        std::vector<int> waypoints{ 1, 2, 3, 4 };
    };

    struct SimNode
    {
        int id = 0;
        bool overworld = true;
        bool important = true;
        bool start = false;
        std::unordered_map<SimNode*, SimPath> paths;
        std::unordered_map<SimNode*, SimPath*> links;
        std::unordered_map<SimNode*, bool> routes;

        void setPathTo(SimNode* target, bool isLink = true)
        {
            if (target == this)
                return;
            paths[target] = SimPath{};
            if (isLink)
                links[target] = &paths[target];
        }

        std::vector<SimNode*> getNodeMap(bool importantOnly = false)
        {
            std::vector<SimNode*> open{ this };
            std::vector<SimNode*> close;
            for (std::size_t i = 0; i < open.size(); ++i)
            {
                SimNode* cur = open[i];
                if (!importantOnly || cur->important)
                    close.push_back(cur);
                for (auto& kv : cur->links)
                {
                    SimNode* next = kv.first;
                    if (std::find(open.begin(), open.end(), next) == open.end())
                        open.push_back(next);
                }
            }
            return close;
        }
    };

    struct SimMap
    {
        std::vector<SimNode*> nodes;
        int deleteCount = 0;

        ~SimMap()
        {
            for (SimNode* n : nodes)
                delete n;
        }

        SimNode* add(int id)
        {
            SimNode* n = new SimNode();
            n->id = id;
            nodes.push_back(n);
            return n;
        }

        void removeLinkTo(SimNode* self, SimNode* target, bool removePaths)
        {
            if (target)
            {
                if (removePaths)
                    self->paths.erase(target);
                self->links.erase(target);
                self->routes.erase(target);
            }
            else
            {
                for (SimNode* other : nodes)
                {
                    if (other == self)
                        continue;
                    removeLinkTo(other, self, removePaths);
                }
                self->links.clear();
                self->paths.clear();
                self->routes.clear();
            }
        }

        void removeNode(SimNode* node)
        {
            if (!node || std::find(nodes.begin(), nodes.end(), node) == nodes.end())
                return;
            removeLinkTo(node, nullptr, true);
            for (SimNode*& tnode : nodes)
            {
                if (tnode == node)
                {
                    delete tnode;
                    tnode = nullptr;
                    ++deleteCount;
                }
            }
            nodes.erase(std::remove(nodes.begin(), nodes.end(), nullptr), nodes.end());
        }

        void removeLowNodes()
        {
            std::vector<SimNode*> goodNodes;
            std::vector<SimNode*> remNodes;
            for (SimNode* node : nodes)
            {
                if (!node->overworld)
                    continue;
                if (std::find(goodNodes.begin(), goodNodes.end(), node) != goodNodes.end())
                    continue;
                if (std::find(remNodes.begin(), remNodes.end(), node) != remNodes.end())
                    continue;
                std::vector<SimNode*> comp = node->getNodeMap(true);
                if (comp.size() < ai::kTravelGenPruneComponentSize)
                {
                    std::vector<SimNode*> removable = ai::TravelGenPrunableComponentMembers(comp,
                        [](SimNode* member) { return member->start; });
                    ai::TravelGenAppendUniqueRemovals(remNodes, removable);
                }
                else
                    goodNodes.insert(goodNodes.end(), comp.begin(), comp.end());
            }
            for (SimNode* node : remNodes)
                removeNode(node);
        }
    };
}

int main()
{
    std::cout << "Starting TravelGraphGenPolicy tests...\n";

    // Constants match the sparse first-boot density rules.
    CHECK(ai::kTravelGenMaxLinksPerNode == 8);
    CHECK(ai::kTravelGenLinkRadius == 400.0f);
    CHECK(ai::kTravelGenExistingRouteMaxRatio == 1.5f);

    // Nearest-poly snap ceiling: up to +3 yd above query Z is allowed, higher is rejected; a snap below is allowed.
    CHECK(ai::TravelGenPolySnapAllowed(10.0f, 10.0f));
    CHECK(ai::TravelGenPolySnapAllowed(10.0f, 13.0f));
    CHECK(!ai::TravelGenPolySnapAllowed(10.0f, 13.1f));
    CHECK(ai::TravelGenPolySnapAllowed(10.0f, 2.0f));

    // Existing route shortcut: < 1.5x direct distance skips the Detour query.
    CHECK(ai::TravelGenExistingRouteSufficient(140.0f, 100.0f));
    CHECK(!ai::TravelGenExistingRouteSufficient(150.0f, 100.0f));
    CHECK(!ai::TravelGenExistingRouteSufficient(200.0f, 100.0f));
    CHECK(!ai::TravelGenExistingRouteSufficient(0.0f, 100.0f));

    // Two-point jump gate: 2 points over 5 yd apart is rejected; 3+ points or <= 5 yd passes.
    CHECK(ai::TravelGenIsTwoPointJump(2, 12.0f));
    CHECK(!ai::TravelGenIsTwoPointJump(2, 5.0f));
    CHECK(!ai::TravelGenIsTwoPointJump(3, 50.0f));

    // Endpoint cliff step rejection: vertical > 10 yd with v/h > 2 is rejected.
    CHECK(ai::TravelGenEndpointStepTooSteep(12.0f, 4.0f));
    CHECK(ai::TravelGenEndpointStepTooSteep(11.0f, 0.0f));
    CHECK(!ai::TravelGenEndpointStepTooSteep(12.0f, 8.0f));
    CHECK(!ai::TravelGenEndpointStepTooSteep(9.5f, 1.0f));

    // Taxi leg guard: bounds pathId, requires legs, same map, distinct nodes.
    CHECK(ai::TravelGenTaxiPathEligible(10, 500, 12, 0, 0, true, true, false));
    CHECK(!ai::TravelGenTaxiPathEligible(500, 500, 12, 0, 0, true, true, false));
    CHECK(!ai::TravelGenTaxiPathEligible(10, 500, 0, 0, 0, true, true, false));
    CHECK(!ai::TravelGenTaxiPathEligible(10, 500, 12, 0, 1, true, true, false));
    CHECK(!ai::TravelGenTaxiPathEligible(10, 500, 12, 36, 36, false, false, false));
    CHECK(!ai::TravelGenTaxiPathEligible(10, 500, 12, 0, 0, true, true, true));

    // World grid indices are 0..63: a probe or a tile load outside them is refused.
    CHECK(ai::TravelGenGridInBounds(0, 0, 64));
    CHECK(ai::TravelGenGridInBounds(48, 31, 64));
    CHECK(ai::TravelGenGridInBounds(63, 63, 64));
    CHECK(!ai::TravelGenGridInBounds(-1, 31, 64));
    CHECK(!ai::TravelGenGridInBounds(48, 64, 64));
    CHECK(!ai::TravelGenGridInBounds(64, 0, 64));

    // Point navmesh probe against a shifted-origin tile mesh with loaded edge tiles:
    // points just inside all four map edges succeed, while points just outside (especially +X/+Y where
    // int(32 - coord / SIZE_OF_GRIDS) used to truncate negative fractions to 0) and non-finite coords fail.
    {
        constexpr int kMaxGrids = 64;
        constexpr float kGridSize = 533.3333f;
        constexpr float kHalfSize = 32.0f * kGridSize;

        struct ShiftedMesh
        {
            float origX = -20000.0f;
            float origY = -19000.0f;
            std::set<std::pair<int, int>> loadedTiles;

            void calcTileLoc(float wx, float wy, int& tx, int& ty) const
            {
                tx = int(std::floor((wy - origY) / kGridSize));
                ty = int(std::floor((wx - origX) / kGridSize));
            }

            bool navMeshTileLoaded(int gridX, int gridY, float px, float py) const
            {
                if (!ai::TravelGenGridInBounds(gridX, gridY, kMaxGrids))
                    return false;
                int tx = 0, ty = 0;
                calcTileLoc(px, py, tx, ty);
                return loadedTiles.count({ tx, ty }) != 0;
            }

            bool isMmapLoadedGrid(int gridX, int gridY) const
            {
                float const cornerX = (32 - gridX) * kGridSize;
                float const cornerY = (32 - gridY) * kGridSize;
                return navMeshTileLoaded(gridX, gridY, cornerX - kGridSize / 4.0f, cornerY - kGridSize / 4.0f);
            }

            bool isMmapLoadedPoint(float wx, float wy) const
            {
                int gridX = 0, gridY = 0;
                if (!ai::TravelGenPointToGrid(wx, wy, kMaxGrids, kGridSize, gridX, gridY))
                    return false;
                return isMmapLoadedGrid(gridX, gridY);
            }
        } mesh;

        // Load all four map-corner edge tiles (0,0), (0,63), (63,0), (63,63) via their interior samples.
        for (int gx : { 0, 63 })
        {
            for (int gy : { 0, 63 })
            {
                float const sampleX = (32 - gx) * kGridSize - kGridSize / 4.0f;
                float const sampleY = (32 - gy) * kGridSize - kGridSize / 4.0f;
                int tx = 0, ty = 0;
                mesh.calcTileLoc(sampleX, sampleY, tx, ty);
                mesh.loadedTiles.insert({ tx, ty });
            }
        }

        // Grid-index overload keeps probing the interior sample and accepts valid edge grids.
        CHECK(mesh.isMmapLoadedGrid(0, 0));
        CHECK(mesh.isMmapLoadedGrid(0, 63));
        CHECK(mesh.isMmapLoadedGrid(63, 0));
        CHECK(mesh.isMmapLoadedGrid(63, 63));
        CHECK(!mesh.isMmapLoadedGrid(-1, 0));
        CHECK(!mesh.isMmapLoadedGrid(64, 0));

        // Points just inside each of the four map edges pass when their corner tile is loaded.
        CHECK(mesh.isMmapLoadedPoint(kHalfSize - 0.1f, kHalfSize - 0.1f));
        CHECK(mesh.isMmapLoadedPoint(kHalfSize - 10.0f, -kHalfSize + 10.0f));
        CHECK(mesh.isMmapLoadedPoint(-kHalfSize + 0.1f, kHalfSize - 0.1f));
        CHECK(mesh.isMmapLoadedPoint(-kHalfSize + 10.0f, -kHalfSize + 10.0f));

        // Points just outside each of the four map edges (including +X/+Y where 32 - coord/SIZE_OF_GRIDS is in (-1, 0))
        // must fail even though the adjacent edge tiles (0,0)/(0,63)/(63,0)/(63,63) are loaded.
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize + 0.1f, kHalfSize - 10.0f));
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize + 100.0f, kHalfSize - 10.0f));
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize + 500.0f, kHalfSize - 10.0f));
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize - 10.0f, kHalfSize + 0.1f));
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize - 10.0f, kHalfSize + 100.0f));
        CHECK(!mesh.isMmapLoadedPoint(-kHalfSize - 0.1f, kHalfSize - 10.0f));
        CHECK(!mesh.isMmapLoadedPoint(-kHalfSize - 100.0f, -kHalfSize + 10.0f));
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize - 10.0f, -kHalfSize - 0.1f));
        CHECK(!mesh.isMmapLoadedPoint(-kHalfSize + 10.0f, -kHalfSize - 100.0f));
        CHECK(!mesh.isMmapLoadedPoint(kHalfSize, 0.0f));
        CHECK(!mesh.isMmapLoadedPoint(-kHalfSize, 0.0f));

        // Non-finite and huge coordinates are refused without float-to-int UB.
        float const nanVal = std::numeric_limits<float>::quiet_NaN();
        float const infVal = std::numeric_limits<float>::infinity();
        CHECK(!mesh.isMmapLoadedPoint(nanVal, 0.0f));
        CHECK(!mesh.isMmapLoadedPoint(0.0f, infVal));
        CHECK(!mesh.isMmapLoadedPoint(-infVal, 0.0f));
        CHECK(!mesh.isMmapLoadedPoint(1e20f, 0.0f));
    }

    // First-boot progress is counted in start nodes, never in candidate attempts: a node on missing tiles can fail any
    // number of pairs, so attempts have no bounded total and must not drive the counter or the log interval.
    CHECK(ai::kTravelGenProgressUpdates == 25);
    CHECK(ai::TravelGenProgressStep(0) == 0);
    CHECK(ai::TravelGenProgressStep(1) == 1);
    CHECK(ai::TravelGenProgressStep(25) == 1);
    CHECK(ai::TravelGenProgressStep(40) == 2);
    CHECK(ai::TravelGenProgressStep(1000) == 40);
    CHECK(!ai::TravelGenProgressDue(0, 1000, 0));
    CHECK(!ai::TravelGenProgressDue(39, 1000, 0));
    CHECK(ai::TravelGenProgressDue(40, 1000, 0));
    CHECK(!ai::TravelGenProgressDue(79, 1000, 40));
    CHECK(ai::TravelGenProgressDue(80, 1000, 40));
    CHECK(ai::TravelGenProgressDue(1000, 1000, 960));
    CHECK(!ai::TravelGenProgressDue(1000, 1000, 1000));
    CHECK(!ai::TravelGenProgressDue(1, 0, 0));

    // A node that fails every attempt still finishes once: 500 failed pairs are one logged node, not 500/8 of a pair
    // total, and a 1000-node pass logs 25 lines however many attempts its nodes spend.
    {
        auto simulate = [](std::uint32_t totalNodes, std::uint32_t attemptsPerNode) {
            std::uint32_t doneNodes = 0, loggedNodes = 0, lines = 0, pairs = 0;
            for (std::uint32_t node = 0; node < totalNodes; ++node)
            {
                for (std::uint32_t attempt = 0; attempt < attemptsPerNode; ++attempt)
                    ++pairs;
                ++doneNodes;
                if (ai::TravelGenProgressDue(doneNodes, totalNodes, loggedNodes))
                {
                    loggedNodes = doneNodes;
                    ++lines;
                }
            }
            return std::make_tuple(doneNodes, pairs, lines);
        };

        auto const [oneDone, onePairs, oneLines] = simulate(1, 500);
        CHECK(oneDone == 1);
        CHECK(onePairs == 500);
        CHECK(oneLines == 1);

        auto const [manyDone, manyPairs, manyLines] = simulate(1000, 500);
        CHECK(manyDone == 1000);
        CHECK(manyPairs == 500000);
        CHECK(manyLines == 25);
    }

    // First-boot walk-link estimate: minutes are spent time scaled by the nodes left over the nodes done.
    CHECK(ai::TravelGenEtaMinutes(0, 0, 100) == 0);
    CHECK(ai::TravelGenEtaMinutes(600, 50, 50) == 10);
    CHECK(ai::TravelGenEtaMinutes(120, 100, 0) == 0);
    CHECK(ai::TravelGenEtaMinutes(599, 10, 90) == 89);

    // Directed low-node pruning: overlapping small components (A -> C and B -> C) must not schedule C for deletion twice,
    // and a surviving component (G1..G5) that had a one-way route entry into C must have it erased.
    {
        std::vector<int> rem;
        ai::TravelGenAppendUniqueRemovals(rem, { 1, 3 });
        ai::TravelGenAppendUniqueRemovals(rem, { 2, 3 });
        CHECK((rem == std::vector<int>{ 1, 3, 2 }));

        SimMap map;
        SimNode* a = map.add(1);
        SimNode* b = map.add(2);
        SimNode* c = map.add(3);
        // Directed links: A -> C, B -> C (no reverse link from C).
        a->setPathTo(c, true);
        b->setPathTo(c, true);

        SimNode* g1 = map.add(10);
        SimNode* g2 = map.add(11);
        SimNode* g3 = map.add(12);
        SimNode* g4 = map.add(13);
        SimNode* g5 = map.add(14);
        g1->setPathTo(g2); g2->setPathTo(g3); g3->setPathTo(g4); g4->setPathTo(g5); g5->setPathTo(g1);
        g1->routes[c] = true;

        map.removeLowNodes();
        CHECK(map.deleteCount == 3);
        CHECK(map.nodes.size() == 5);
        CHECK(g1->routes.find(c) == g1->routes.end());
    }

    // A race start keeps its node when its cluster is below the pruning bound; the cluster's other nodes still go, and a
    // start inside a component that survives is untouched. The join target must itself survive pruning.
    {
        CHECK(ai::kTravelGenPruneComponentSize == 5);
        CHECK(!ai::TravelGenStartJoinCandidateUsable(0));
        CHECK(!ai::TravelGenStartJoinCandidateUsable(4));
        CHECK(ai::TravelGenStartJoinCandidateUsable(5));
        CHECK(ai::TravelGenStartJoinCandidateUsable(1000));

        std::vector<int> const cluster{ 1, 2, 3, 4 };
        auto prunable = ai::TravelGenPrunableComponentMembers(cluster, [](int node) { return node == 1; });
        CHECK((prunable == std::vector<int>{ 2, 3, 4 }));
        CHECK(ai::TravelGenPrunableComponentMembers(cluster, [](int) { return false; }) == cluster);
        CHECK(ai::TravelGenPrunableComponentMembers(std::vector<int>{ 1, 2, 3, 4, 5 },
            [](int) { return false; }).empty());

        SimMap map;
        SimNode* start = map.add(1);
        start->start = true;
        SimNode* neighbour = map.add(2);
        start->setPathTo(neighbour);
        neighbour->setPathTo(start);
        map.add(3); // an isolated below-bound node, not a start: pruned as before

        map.removeLowNodes();
        CHECK(map.deleteCount == 2);
        CHECK(map.nodes.size() == 1);
        CHECK(map.nodes[0] == start);
    }

    // Every race the pool can roll names a start node (the Skyborne pair is playable past MAX_RACES); two races sharing a
    // spawn share the name, so their node is reused.
    {
        static constexpr std::uint32_t const races[] = { 1, 2, 3, 4, 5, 6, 7, 8, 95, 96 };
        std::set<std::string> names;
        for (std::uint32_t race : races)
        {
            CHECK(TortoiseBots::world::CompositionRaceBit(std::uint8_t(race)) != 0);
            char const* name = ai::TravelGenRaceStartName(race);
            CHECK(name != nullptr);
            names.insert(name);
        }
        CHECK(names.size() == 7);
        CHECK(std::string(ai::TravelGenRaceStartName(3)) == "Dwarf and Gnome");
        CHECK(std::string(ai::TravelGenRaceStartName(7)) == "Dwarf and Gnome");
        CHECK(std::string(ai::TravelGenRaceStartName(2)) == "Orc and Troll");
        CHECK(std::string(ai::TravelGenRaceStartName(8)) == "Orc and Troll");
        CHECK(std::string(ai::TravelGenRaceStartName(95)) == "Skyborne");
        CHECK(std::string(ai::TravelGenRaceStartName(96)) == "Skyborne");
        CHECK(TortoiseBots::world::CompositionRaceBit(9) == 0);
        CHECK(ai::TravelGenRaceStartName(9) == nullptr);
        CHECK(ai::TravelGenRaceStartName(94) == nullptr);
    }

    // First-boot notice policy: reuse is promised only when an empty-store build persisted >= 1 node.
    CHECK(ai::DecideTravelGenPersistNotice(false, true, 100) == ai::TravelGenPersistNotice::None);
    CHECK(ai::DecideTravelGenPersistNotice(false, true, 0) == ai::TravelGenPersistNotice::None);
    CHECK(ai::DecideTravelGenPersistNotice(false, false, 0) == ai::TravelGenPersistNotice::None);
    CHECK(ai::DecideTravelGenPersistNotice(true, false, 0) == ai::TravelGenPersistNotice::NotWritable);
    CHECK(ai::DecideTravelGenPersistNotice(true, true, 0) == ai::TravelGenPersistNotice::EmptyStoreRemains);
    CHECK(ai::DecideTravelGenPersistNotice(true, true, 1) == ai::TravelGenPersistNotice::SavedReuseOnNextBoot);

    // Two-boot simulation: when every generated overworld component is pruned (< 5 nodes), the saver writes 0 nodes,
    // emits EmptyStoreRemains (not SavedReuseOnNextBoot), and the second boot sees an empty store and builds again.
    {
        std::size_t storedNodes = 0;
        auto runBoot = [&](bool addLargeComponent, bool writable) {
            bool const fromEmptyStore = (storedNodes == 0);
            SimMap map;
            if (fromEmptyStore)
            {
                SimNode* a = map.add(1);
                SimNode* b = map.add(2);
                a->setPathTo(b, true);
                if (addLargeComponent)
                {
                    SimNode* n1 = map.add(10);
                    SimNode* n2 = map.add(11);
                    SimNode* n3 = map.add(12);
                    SimNode* n4 = map.add(13);
                    SimNode* n5 = map.add(14);
                    n1->setPathTo(n2); n2->setPathTo(n3); n3->setPathTo(n4); n4->setPathTo(n5); n5->setPathTo(n1);
                }
                map.removeLowNodes();
            }
            if (writable && fromEmptyStore)
                storedNodes = map.nodes.size();
            return ai::DecideTravelGenPersistNotice(fromEmptyStore, writable, writable ? storedNodes : 0);
        };

        // Degraded world: pruned to 0 -> EmptyStoreRemains on boot 1, and boot 2 still sees empty store.
        CHECK(runBoot(false, true) == ai::TravelGenPersistNotice::EmptyStoreRemains);
        CHECK(storedNodes == 0);
        CHECK(runBoot(false, true) == ai::TravelGenPersistNotice::EmptyStoreRemains);
        CHECK(storedNodes == 0);

        // Unwritable store: NotWritable on boot 1, and boot 2 still sees empty store.
        CHECK(runBoot(true, false) == ai::TravelGenPersistNotice::NotWritable);
        CHECK(storedNodes == 0);

        // Healthy world: SavedReuseOnNextBoot on boot 1, then None on boot 2 (store is loaded, not rebuilt).
        CHECK(runBoot(true, true) == ai::TravelGenPersistNotice::SavedReuseOnNextBoot);
        CHECK(storedNodes == 5);
        CHECK(runBoot(true, true) == ai::TravelGenPersistNotice::None);
    }

    // First-boot build working set: the tile key packs the map and both grid indices, so two tiles never collide; the
    // cache is oldest-first, refreshes on touch, never grows past its limit, hands back the oldest key to unload, and can
    // drop one map's tiles while keeping another's.
    CHECK(ai::TravelGenTileKey(0, 0, 0) != ai::TravelGenTileKey(0, 0, 1));
    CHECK(ai::TravelGenTileKey(0, 1, 0) != ai::TravelGenTileKey(0, 0, 1));
    CHECK(ai::TravelGenTileKey(1, 0, 0) != ai::TravelGenTileKey(0, 0, 0));
    {
        ai::TravelGenTile const tile = ai::TravelGenUnpackTile(ai::TravelGenTileKey(571, 13, 29));
        CHECK(tile.mapId == 571);
        CHECK(tile.gridX == 13);
        CHECK(tile.gridY == 29);
    }
    {
        ai::TravelGenTileCache cache(3);
        CHECK(cache.Size() == 0);
        CHECK(!cache.Insert(ai::TravelGenTileKey(0, 1, 1)));   // room: nothing to unload
        CHECK(!cache.Insert(ai::TravelGenTileKey(0, 1, 2)));
        CHECK(!cache.Insert(ai::TravelGenTileKey(0, 1, 3)));
        CHECK(cache.Size() == 3);

        // Re-inserting a held tile only refreshes it: it is not the next eviction.
        CHECK(!cache.Insert(ai::TravelGenTileKey(0, 1, 1)));
        CHECK(cache.Size() == 3);

        // A fourth tile evicts the oldest surviving one (1,2), not the refreshed (1,1).
        std::optional<std::uint64_t> evicted = cache.Insert(ai::TravelGenTileKey(0, 1, 4));
        CHECK(evicted.has_value());
        CHECK(*evicted == ai::TravelGenTileKey(0, 1, 2));
        CHECK(cache.Size() == 3);

        // TakeMap hands back one map's keys and keeps the other maps' tiles.
        std::optional<std::uint64_t> const full = cache.Insert(ai::TravelGenTileKey(1, 0, 0));
        CHECK(full.has_value());
        CHECK(*full == ai::TravelGenTileKey(0, 1, 3));
        CHECK(cache.Size() == 3);
        std::vector<std::uint64_t> const gone = cache.TakeMap(0);
        CHECK(gone.size() == 2);   // (0,1,1) and (0,1,4)
        CHECK(cache.Size() == 1);
        for (std::uint64_t key : gone)
            CHECK(ai::TravelGenUnpackTile(key).mapId == 0);
        std::vector<std::uint64_t> const rest = cache.TakeAll();
        CHECK(rest.size() == 1);
        CHECK(rest[0] == ai::TravelGenTileKey(1, 0, 0));
        CHECK(cache.Size() == 0);
    }

    // The build's pace knob: one pause per 50 finished nodes, never on node 0 (before any work was done) and never when
    // the knob is 0 (the caller checks that separately).
    CHECK(!ai::TravelGenPauseDue(0));
    CHECK(!ai::TravelGenPauseDue(1));
    CHECK(!ai::TravelGenPauseDue(49));
    CHECK(ai::TravelGenPauseDue(50));
    CHECK(!ai::TravelGenPauseDue(51));
    CHECK(ai::TravelGenPauseDue(100));
    CHECK(ai::TravelGenPauseDue(ai::kTravelGenPauseEveryNodes * 7));

    std::cout << "travel graph gen policy: OK\n";
    return 0;
}
