// R6 (review items 2, 3, 7): the run glue's liquid rule (forever/src/host/run/TbRunLiquid.h), core-free.
//   g++ -std=c++17 -Wall -Wextra -I. forever/tools/test_run_liquid.cpp -o /tmp/t && /tmp/t
// Each case names what it would have been on the code before the fix.
#include "forever/src/host/run/TbRunLiquid.h"
#include "runtime/DungeonRunPolicy.h"

#include <cstdio>
#include <vector>

namespace L = TortoiseBots::run::liquid;
namespace DR = TortoiseBots::DungeonRun;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// The rule the facts and the stand search used before the fix: the status compared for equality, the level never read.
static bool OldRule(std::uint32_t status) { return status == 0x04 || status == 0x08; }

struct P { float x, y, z; };

int main()
{
    // item 2: ForeverCore ORs OCEAN_FLOOR (0x10) into the status near a floor: a bot standing on the floor of a lava pool reads 0x04|0x10.
    CHECK(L::PointRefused(0x04 | 0x10, 5.0f, 0.0f));          // new: refused
    CHECK(!OldRule(0x04 | 0x10));                             // old: passed (the bug)
    CHECK(L::PointRefused(0x08 | 0x10, 5.0f, 0.0f));          // under water on the floor
    CHECK(L::PointRefused(0x04, 5.0f, 0.0f) && L::PointRefused(0x08, 5.0f, 0.0f));
    CHECK(!L::PointRefused(0, 99.0f, 0.0f));                  // no liquid: the level is not read

    // item 3: a path laid ON the lava surface reads ABOVE_WATER (0x01); the level rule refuses it at the point's own z (the old read was 0.5 yd up).
    CHECK(L::PointRefused(0x01, 10.0f, 10.0f));               // surface exactly at z
    CHECK(L::PointRefused(0x01, 9.5f, 10.0f));                // 0.5 yd under z: within the 0.6 slack
    CHECK(!L::PointRefused(0x01, 9.3f, 10.0f));               // 0.7 yd under: dry enough
    CHECK(L::PointRefused(0x02, 10.2f, 10.0f));               // walking on it
    CHECK(!L::PointRefused(0x01, 2.0f, 10.0f));               // lava far below the walk: fine
    CHECK(!OldRule(0x01));                                    // old: ABOVE_WATER never refused

    // item 3 and 7: a lava strip BETWEEN two dry ends. The strip is 2 yd wide at x 10..12; the line runs x 0 -> 20 at z 0.
    auto strip = [](float x, float, float) { return x >= 10.0f && x <= 12.0f; };
    CHECK(L::SegmentRefused(0, 0, 0, 20, 0, 0, strip));       // sampled every <= 1.5 yd: caught
    CHECK(!strip(0, 0, 0) && !strip(20, 0, 0));               // an end-point-only test (the old one) sees nothing
    CHECK(!L::SegmentRefused(0, 0, 0, 9.5f, 0, 0, strip));    // a line that stops before the strip is clear
    CHECK(L::SegmentRefused(0, 0, 0, 10.5f, 0, 0, strip));    // ... and one that ends inside it is not
    // a long line stays within the sample bound: 100 yd = 67 samples + 1
    int calls = 0;
    L::SegmentRefused(0, 0, 0, 100, 0, 0, [&calls](float, float, float) { ++calls; return false; });
    CHECK(calls == 68);
    int zero = 0;                                             // a zero-length line still asks its point twice at most
    L::SegmentRefused(5, 5, 5, 5, 5, 5, [&zero](float, float, float) { ++zero; return false; });
    CHECK(zero >= 1 && zero <= 2);

    // a path: vertices and legs
    std::vector<P> path = { {0, 0, 0}, {8, 0, 0}, {8, 10, 0}, {20, 10, 0} };
    auto lavaAt = [](float x, float y, float) { return x >= 13.0f && x <= 14.0f && y > 9.0f && y < 11.0f; };
    CHECK(L::PathRefused(path, path.size(), lavaAt));         // the last leg crosses it though no vertex is in it
    auto none = [](float, float, float) { return false; };
    CHECK(!L::PathRefused(path, path.size(), none));
    std::vector<P> single = { {1, 2, 3} };
    CHECK(L::PathRefused(single, 1, [](float, float, float) { return true; }));

    // round 2: the move rule. A mover that starts in liquid may leave it, only as one contiguous wet prefix; the destination is always dry.
    // Lines along x at z 0; "wet" is a predicate on x.
    auto wetUntil = [](float edge) { return [edge](float x, float, float) { return x < edge; }; };          // wet for x < edge
    // wet -> dry: starts in a pool 0..6, walks out to 20: accepted
    CHECK(!L::SegmentPrefixRefused(0, 0, 0, 20, 0, 0, wetUntil(6.0f)));
    // wet -> wet: the whole line submerged (pool 0..30), the end in liquid: refused
    CHECK(L::SegmentPrefixRefused(0, 0, 0, 20, 0, 0, wetUntil(30.0f)));
    // wet -> dry -> wet: out of the pool, then across another lava area 12..14: refused
    auto twoPools = [](float x, float, float) { return x < 6.0f || (x >= 12.0f && x <= 14.0f); };
    CHECK(L::SegmentPrefixRefused(0, 0, 0, 20, 0, 0, twoPools));
    // wet destination from a dry origin: refused (the end sample is wet)
    auto endWet = [](float x, float, float) { return x >= 18.0f; };
    CHECK(L::SegmentPrefixRefused(0, 0, 0, 20, 0, 0, endWet));
    // dry -> dry stays accepted; dry origin crossing a strip refused (empty prefix)
    CHECK(!L::SegmentPrefixRefused(0, 0, 0, 20, 0, 0, [](float, float, float) { return false; }));
    CHECK(L::SegmentPrefixRefused(0, 0, 0, 20, 0, 0, strip));
    // the same rule over a path (vertices and legs in order)
    std::vector<P> out = { {0, 0, 0}, {8, 0, 0}, {20, 0, 0} };
    CHECK(!L::PathPrefixRefused(out, out.size(), wetUntil(6.0f)));
    CHECK(L::PathPrefixRefused(out, out.size(), wetUntil(30.0f)));
    CHECK(L::PathPrefixRefused(out, out.size(), twoPools));
    CHECK(L::PathPrefixRefused(out, out.size(), endWet));
    // the OLD exemption (clear everything when the origin is wet) would have accepted the three refused cases
    auto oldExempt = [](bool originWet, bool refusedOnWay) { return originWet ? false : refusedOnWay; };
    CHECK(!oldExempt(true, true));

    // ---- wading: a run-issued move may cross water up to kSwimDepthYd deep, never swimming water ----
    // The point rule, in the order the core's liquid read gives it (status, level, depth_level = the ground under the liquid).
    CHECK(L::kSwimDepthYd == 2.03128f);                                           // ForeverCore's UNDER_WATER band (collision height)
    std::uint32_t const water = L::kWadeTypeWater;
    CHECK(L::WadePointOf(0, 99.0f, 0.0f, 0.0f, water) == L::WadeWay::Dry);          // no liquid
    CHECK(L::WadePointOf(0x04, 10.4f, 9.5f, 10.0f, water) == L::WadeWay::Shallow);  // 0.9 yd deep: a walk
    CHECK(L::WadePointOf(0x04, 10.4f, 9.1f, 10.0f, water) == L::WadeWay::Shallow);  // 1.3 yd deep: still a walk
    CHECK(L::WadePointOf(0x04, 10.4f, 8.1f, 10.0f, water) == L::WadeWay::Refused);  // 2.3 yd deep: past the swim band
    CHECK(L::WadePointOf(0x04, 10.4f, 8.37f, 10.0f, water) == L::WadeWay::Shallow); // 2.03 yd: just inside the band
    CHECK(L::WadePointOf(0x04, 10.4f, 8.36f, 10.0f, water) == L::WadeWay::Refused); // a hair past it: swim water
    CHECK(L::WadePointOf(0x04, 10.4f, 7.0f, 10.0f, water) == L::WadeWay::Refused);  // 3.4 yd deep
    CHECK(L::WadePointOf(0x08 | 0x10, 5.0f, 4.0f, 0.0f, water) == L::WadeWay::Refused); // under water on the floor: swimming
    CHECK(L::WadePointOf(0x01, 9.3f, 8.0f, 10.0f, water) == L::WadeWay::Dry);       // surface 0.7 below the walk: dry enough
    CHECK(L::WadePointOf(0x01, 9.7f, 8.2f, 10.0f, water) == L::WadeWay::Shallow);   // within the 0.6 slack, 1.5 deep
    CHECK(L::WadePointOf(0x02, 10.2f, 9.1f, 10.0f, L::kWadeTypeOcean) == L::WadeWay::Shallow); // ocean water wades
    // Lava, slime and dark water never wade, however shallow (the lava refusal RFC relies on stays); liquid far below is dry.
    CHECK(L::WadePointOf(0x01, 9.7f, 8.2f, 10.0f, 0x01) == L::WadeWay::Refused);    // magma, 1.5 deep
    CHECK(L::WadePointOf(0x04, 10.4f, 10.2f, 10.0f, 0x04) == L::WadeWay::Refused);  // slime, 0.2 deep
    CHECK(L::WadePointOf(0x02, 10.2f, 10.0f, 10.0f, 0x10) == L::WadeWay::Refused);  // dark water, 0.2 deep
    CHECK(L::WadePointOf(0x01, 2.0f, 1.0f, 10.0f, 0x01) == L::WadeWay::Dry);        // lava far below the walk
    // A mixed flag word is not water either: a hazardous bit ORed with water or ocean refuses.
    CHECK(L::WadePointOf(0x02, 10.2f, 10.0f, 10.0f, 0x02 | 0x10) == L::WadeWay::Refused); // ocean | dark water
    CHECK(L::WadePointOf(0x02, 10.2f, 10.0f, 10.0f, 0x08 | 0x01) == L::WadeWay::Refused); // water | magma
    CHECK(L::WadePointOf(0x02, 10.2f, 10.0f, 10.0f, 0x08 | 0x04) == L::WadeWay::Refused); // water | slime
    CHECK(L::WadePointOf(0x02, 10.2f, 10.0f, 10.0f, 0x08 | 0x02) == L::WadeWay::Shallow); // water | ocean is still water
    // The RFC rule on the same shallow point refuses: that is what a player's own `cmd move` still gets.
    CHECK(L::PointRefused(0x04, 10.4f, 10.0f));
    // A hop across a shallow strip: a run-issued move passes the wade rule, the same hop from a player pauses (the exact
    // pair the executor chooses between: PathWadeRefused for the run's own move, PathPrefixRefused for a human's).
    std::vector<P> crossing = { {0, 0, 0}, {20, 0, 0} };
    auto shallowStrip = [](float x, float, float) { return x >= 8.0f && x <= 12.0f ? L::WadeWay::Shallow : L::WadeWay::Dry; };
    auto deepStrip = [](float x, float, float) { return x >= 8.0f && x <= 12.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    CHECK(!L::PathWadeRefused(crossing, crossing.size(), shallowStrip));
    CHECK(L::PathWadeRefused(crossing, crossing.size(), deepStrip));
    auto wetStrip = [](float x, float, float) { return x >= 8.0f && x <= 12.0f; };
    CHECK(L::PathPrefixRefused(crossing, crossing.size(), wetStrip));              // a human move: the RFC pause
    CHECK(!L::PathPrefixRefused(crossing, crossing.size(), [](float, float, float) { return false; }));
    // The executor's own choice, both ways on the same shallow hop: a player's move pauses, the run's move crosses.
    auto hopRefused = [&](bool fromRun) {
        return fromRun ? L::PathWadeRefused(crossing, crossing.size(), shallowStrip)
                       : L::PathPrefixRefused(crossing, crossing.size(), wetStrip);
    };
    CHECK(hopRefused(false));                                                     // a human move: "crosses or ends in liquid", the pause
    CHECK(!hopRefused(true));                                                     // a run-issued move and a shallow hop: walked
    // A wet destination (the shallows themselves): the wade rule's destination sample is read the same way.
    auto wetEnd = [](float x, float, float) { return x >= 18.0f ? L::WadeWay::Shallow : L::WadeWay::Dry; };
    CHECK(!L::PathWadeRefused(crossing, crossing.size(), wetEnd));
    auto swimmingEnd = [](float x, float, float) { return x >= 18.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    CHECK(L::PathWadeRefused(crossing, crossing.size(), swimmingEnd));
    // The samples are the move rule's: a short strip between two dry ends is caught (every <= 1.5 yd), as is a one-point path.
    std::vector<P> narrow = { {0, 0, 0}, {20, 0, 0} };
    auto narrowDeep = [](float x, float, float) { return x > 10.5f && x < 11.5f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    CHECK(L::PathWadeRefused(narrow, narrow.size(), narrowDeep));
    std::vector<P> one = { {1, 2, 3} };
    CHECK(!L::PathWadeRefused(one, one.size(), [](float, float, float) { return L::WadeWay::Shallow; }));
    CHECK(L::PathWadeRefused(one, one.size(), [](float, float, float) { return L::WadeWay::Refused; }));
    // The hop's MIDDLE point (a path vertex between dry ends), the point the live river hop is walked in parts through: shallow
    // passes for a run-issued move, deep refuses, and shallow from a player still pauses with the RFC rule.
    std::vector<P> middles = { {0, 0, 0}, {10, 0, 0}, {20, 0, 0} };
    auto midShallow = [](float x, float, float) { return x > 9.0f && x < 11.0f ? L::WadeWay::Shallow : L::WadeWay::Dry; };
    auto midDeep = [](float x, float, float) { return x > 9.0f && x < 11.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    CHECK(!L::PathWadeRefused(middles, middles.size(), midShallow));             // run-issued, shallow middle: walked
    CHECK(L::PathWadeRefused(middles, middles.size(), midDeep));                 // run-issued, deep middle: pauses
    CHECK(L::PathPrefixRefused(middles, middles.size(), wetStrip));              // a human move over the same shallow water: pauses
    // The log's kept sample is the deepest wet one (a refused sample wins over a wading one, deeper within the same kind).
    L::WadeSample trace;
    trace.Keep(L::WadeWay::Dry, 0, 0.0f, 1.0f, 1.0f, 1.0f);
    trace.Keep(L::WadeWay::Shallow, 0x01, 0.3f, 10.0f, 0.0f, 0.0f);
    trace.Keep(L::WadeWay::Shallow, 0x04, 1.1f, 11.0f, 0.0f, 0.0f);
    CHECK(trace.samples == 3 && trace.wetSamples == 2 && !trace.refused && trace.depth == 1.1f && trace.status == 0x04);
    trace.Keep(L::WadeWay::Refused, 0x08, 2.0f, 12.0f, 0.0f, 0.0f);
    CHECK(trace.refused && trace.depth == 2.0f && trace.x == 12.0f);
    trace.Keep(L::WadeWay::Refused, 0x04, 1.9f, 13.0f, 0.0f, 0.0f);
    CHECK(trace.refused && trace.depth == 2.0f && trace.x == 12.0f);            // a shallower refusal does not replace it
    // TortoiseBots.Run.WadeDepthYd is read at the point of use: a reload changes the next hop (1.5 yd is a walk at the
    // shipped 2.03 yd, swim water at a tuned 1.0).
    {
        DR::RunTuning tuned;
        tuned.wadeDepthYd = 1.0f;
        DR::SetTuning(tuned);
        CHECK(L::WadePointOf(0x04, 10.4f, 8.9f, 10.0f, water) == L::WadeWay::Refused); // 1.5 yd deep
        DR::SetTuning(DR::RunTuning{});
        CHECK(L::WadePointOf(0x04, 10.4f, 8.9f, 10.0f, water) == L::WadeWay::Shallow);
    }

    // #947 (mara-10): the lead stood in a damaging pool (slime with a damage spell: Refused at every sample of the pool, however
    // shallow) after chasing a fleeing larva into it, and the run's move to the stand on the shore was refused "crosses or ends in
    // liquid" because the START was in liquid. The refused samples are the way OUT of it only: one contiguous prefix from the
    // origin, then dry or shallow samples to the end.
    std::vector<P> outOfPool = { {20, 0, 0}, {40, 0, 0} };                      // the lead at x=20, in the pool x 10..30
    auto damagingPool = [](float x, float, float) { return x >= 10.0f && x <= 30.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    CHECK(!L::PathWadeRefused(outOfPool, outOfPool.size(), damagingPool));               // a wet start walking out to a dry end: walked
    CHECK(!L::SegmentWadeRefused(20, 0, 0, 40, 0, 0, damagingPool));                     // the same for the move-direct line
    std::vector<P> deeperIn = { {20, 0, 0}, {25, 0, 0} };
    CHECK(L::PathWadeRefused(deeperIn, deeperIn.size(), damagingPool));                  // ending in the pool: refused
    std::vector<P> outAndIn = { {20, 0, 0}, {40, 0, 0}, {20, 0, 0} };
    CHECK(L::PathWadeRefused(outAndIn, outAndIn.size(), damagingPool));                  // out and back in: refused
    std::vector<P> acrossPool = { {0, 0, 0}, {40, 0, 0} };
    CHECK(L::PathWadeRefused(acrossPool, acrossPool.size(), damagingPool));              // a dry start across the pool: still refused
    CHECK(L::SegmentWadeRefused(0, 0, 0, 40, 0, 0, damagingPool));
    {
        // The trace the executor keeps says the same, and names the sample that decided.
        L::WadeSample trace2;
        for (float x = 20.0f; x <= 40.0f; x += 1.5f)
            trace2.Keep(damagingPool(x, 0, 0), x <= 30.0f ? 0x04 : 0, 1.0f, x, 0.0f, 0.0f);
        CHECK(!trace2.prefix.Refused());                                          // out of the pool: no refusal (the kept sample stays refused)
        CHECK(trace2.refused);
        L::WadeSample trace3;
        for (float x = 0.0f; x <= 40.0f; x += 1.5f)
            trace3.Keep(damagingPool(x, 0, 0), x >= 10.0f && x <= 30.0f ? 0x04 : 0, 1.0f, x, 0.0f, 0.0f);
        CHECK(trace3.prefix.Refused());
        float wx = 0, wy = 0, wz = 0;
        trace3.prefix.Where(wx, wy, wz);
        CHECK(wx >= 10.0f && wx <= 11.6f);                                        // the first refused sample after the dry ones
    }

    {
        // The swim mode reads the same way out (SwimState::startPrefixOk, set for a run's own move): a start in a damaging liquid
        // that the route leaves is walked; one that never leaves it, goes deeper in after leaving, or ends in it refuses; a stand's
        // route (the flag off) keeps the every-sample rule.
        auto swimRead = [](float x, float, float) { return x >= 10.0f && x <= 30.0f ? L::SwimWay::Refused : L::SwimWay::Dry; };
        std::vector<P> out = { {20, 0, 0}, {40, 0, 0} };
        L::SwimState on;
        on.startPrefixOk = true;
        CHECK(!L::PathSwimRefused(out, out.size(), swimRead, &on));
        L::SwimState seg;
        seg.startPrefixOk = true;
        CHECK(!L::SegmentSwimRefused(20, 0, 0, 40, 0, 0, swimRead, &seg));
        L::SwimState off;
        CHECK(L::PathSwimRefused(out, out.size(), swimRead, &off));                   // a stand's route: refused as before
        L::SwimState deeper;
        deeper.startPrefixOk = true;
        std::vector<P> in = { {20, 0, 0}, {25, 0, 0} };
        CHECK(L::PathSwimRefused(in, in.size(), swimRead, &deeper) && deeper.decided);  // the whole route in the liquid: refused
        L::SwimState back;
        back.startPrefixOk = true;
        std::vector<P> outIn = { {20, 0, 0}, {40, 0, 0}, {20, 0, 0} };
        CHECK(L::PathSwimRefused(outIn, outIn.size(), swimRead, &back));                // out and back in: refused
        L::SwimState across;
        across.startPrefixOk = true;
        std::vector<P> acr = { {0, 0, 0}, {40, 0, 0} };
        CHECK(L::PathSwimRefused(acr, acr.size(), swimRead, &across));                  // a dry start across it: refused
        // The wet-target move (RunMoveToWetRefused): a start in the damaging liquid walks out to water.
        auto wadeRead = [](float x, float, float) { return x >= 10.0f && x <= 30.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
        auto swimOrWater = [](float x, float, float) {
            return x >= 10.0f && x <= 30.0f ? L::SwimWay::Refused : x >= 60.0f ? L::SwimWay::Swim : L::SwimWay::Dry;
        };
        std::vector<P> toWater = { {22, 0, 0}, {40, 0, 0}, {70, 0, 0} };
        L::SwimState wet;
        wet.startPrefixOk = true;
        CHECK(!L::RunMoveToWetRefused(toWater, toWater.size(), wadeRead, swimOrWater, &wet));
        L::SwimState wetOff;
        CHECK(L::RunMoveToWetRefused(toWater, toWater.size(), wadeRead, swimOrWater, &wetOff));
    }

    {
        // The wet prefix is the way OUT of the liquid, not a route through it: it is capped (kStartPrefixMaxYd, 10 yd). A lead 9 yd
        // from the pool's edge walks out; one 15 yd inside it, whose route stays in the liquid across it to a far stand, is refused.
        CHECK(L::kStartPrefixMaxYd == 10.0f);
        auto pool2 = [](float x, float, float) { return x >= 10.0f && x <= 30.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
        std::vector<P> near = { {21, 0, 0}, {40, 0, 0} };
        std::vector<P> far = { {15, 0, 0}, {40, 0, 0} };
        CHECK(!L::PathWadeRefused(near, near.size(), pool2));                        // 9 yd of prefix: walked
        CHECK(L::PathWadeRefused(far, far.size(), pool2));                           // 15 yd of prefix: refused
        CHECK(L::SegmentWadeRefused(15, 0, 0, 40, 0, 0, pool2));
        L::WadeSample cap;
        for (float x = 15.0f; x <= 40.0f; x += 1.5f)
            cap.Keep(pool2(x, 0, 0), x <= 30.0f ? 0x04 : 0, 1.0f, x, 0.0f, 0.0f);
        float cx = 0, cy = 0, cz = 0;
        cap.prefix.Where(cx, cy, cz);
        CHECK(cap.prefix.Refused() && cx > 25.0f && cx < 27.0f);                     // decided where the prefix ran past 10 yd
        auto swimPool = [](float x, float, float) { return x >= 10.0f && x <= 30.0f ? L::SwimWay::Refused : L::SwimWay::Dry; };
        L::SwimState sNear, sFar;
        sNear.startPrefixOk = true;
        sFar.startPrefixOk = true;
        CHECK(!L::PathSwimRefused(near, near.size(), swimPool, &sNear));
        CHECK(L::PathSwimRefused(far, far.size(), swimPool, &sFar) && sFar.decided);
    }

    // ---- the run's own move: the permission (DR::MoveMayWade: the origin flag and a live plan step), then the wade rule ----
    // Live run 4, step 60 of leg 6: the run's move to -30.3 133.5 was refused over a 0.2 yd cell at -28.5 135.4, on a
    // leg whose rows carry no wet bit, with the lead dry at -8.7 157.1. Live run 3: the run's cross-leg regroup at
    // -37.2 291.3 crossed the leg 4 river while the current step was leg 5. Both are run-issued moves: they wade.
    CHECK(DR::MoveMayWade(true, true));
    CHECK(!DR::MoveMayWade(false, true));                                      // a player's `.tb cmd move`: the RFC rule
    std::vector<P> step60 = { {-8.7f, 157.1f, -106.2f}, {-30.3f, 133.5f, -105.1f} };
    auto oneShallow = [](float x, float, float) { return x > -30.0f && x < -27.0f ? L::WadeWay::Shallow : L::WadeWay::Dry; };
    auto oneDeep = [](float x, float, float) { return x > -30.0f && x < -27.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    CHECK(!L::PathWadeRefused(step60, step60.size(), oneShallow));             // the step-60 0.2 yd cell: the run walks it
    CHECK(L::PathWadeRefused(step60, step60.size(), oneDeep));                 // deep water on any leg pauses the same move
    // The same 0.2 yd cell as the log read it (status 0x01, level -105.9, depth 0.2, walk z -105.4): the RFC point rule
    // refuses it for a human commander (surface within 0.6 yd of the walk), and the wade rule reads it as shallow.
    CHECK(L::PointRefused(0x01, -105.9f, -105.4f));
    CHECK(L::WadePointOf(0x01, -105.9f, -106.1f, -105.4f, L::kWadeTypeWater) == L::WadeWay::Shallow);
    CHECK(L::PathPrefixRefused(step60, step60.size(), [](float, float, float) { return true; }));
    // The run's regroup across shallow water passes; a player's identical move pauses with the RFC rule.
    std::vector<P> regroup = { {-21.6f, 251.4f, -104.2f}, {-37.2f, 291.3f, -104.8f} };
    auto shallow = [](float, float, float) { return L::WadeWay::Shallow; };
    auto deep = [](float, float, float) { return L::WadeWay::Refused; };
    CHECK(!L::PathWadeRefused(regroup, regroup.size(), shallow));              // the run's regroup across shallow water passes
    CHECK(L::PathPrefixRefused(regroup, regroup.size(), [](float, float, float) { return true; }));   // the human `cmd move` pauses
    CHECK(L::PathWadeRefused(regroup, regroup.size(), deep));                  // deep water always pauses, permission or not
    // Deep water under the permission: the run's move is judged by the real sample rule (WadePointOf over a synthetic bed),
    // so a bed 3 yd under the surface refuses the hop whatever the origin, and a bed 1 yd under walks it. A human's move
    // over the same shallow hop pauses with the RFC rule (wetStrip, above). The wet bit is no input of the permission.
    auto bedAt = [](float bed) {
        return [bed](float x, float, float z) {
            return x >= 8.0f && x <= 12.0f ? L::WadePointOf(0x04, 10.0f, bed, z, L::kWadeTypeWater) : L::WadeWay::Dry;
        };
    };
    bool const runMay = DR::MoveMayWade(true, true);
    CHECK(runMay && !L::PathWadeRefused(crossing, crossing.size(), bedAt(9.0f)));  // 1 yd of water: the run walks it
    CHECK(runMay && L::PathWadeRefused(crossing, crossing.size(), bedAt(7.0f)));   // 3 yd of water: the run pauses (depth)
    CHECK(!DR::MoveMayWade(false, true) && L::PathPrefixRefused(crossing, crossing.size(), wetStrip));  // a human pauses

    // ---- a run-issued move over deep water (AiPlayerbot.DungeonRunSwim): the permission and the swim rule ----
    CHECK(DR::MoveMaySwim(true, true, true));                                 // the knob on, the run's own move, a live step
    CHECK(!DR::MoveMaySwim(true, true, false));                               // the knob off: the dry rule everywhere
    CHECK(!DR::MoveMaySwim(false, true, true));                               // a player's `.tb cmd move`
    CHECK(!DR::MoveMaySwim(true, false, true));                               // no live plan step
    // A point: water and ocean pass at any depth (the destination may be deep water); magma, dark water and a liquid that
    // names a damage spell refuse.
    CHECK(L::SwimPointOf(0x04, 10.0f, 1.0f, 9.0f, L::kWadeTypeWater) == L::SwimWay::Swim);
    CHECK(L::SwimPointOf(0x04 | 0x10, 10.0f, 1.0f, 9.0f, L::kWadeTypeWater) == L::SwimWay::Swim);  // OCEAN_FLOOR ORed in
    CHECK(L::SwimPointOf(0x01, 10.0f, 9.0f, 10.0f, L::kWadeTypeOcean) == L::SwimWay::Swim);
    CHECK(L::SwimPointOf(0x01, 10.0f, 9.0f, 10.0f, L::kWadeTypeMagma) == L::SwimWay::Refused);
    CHECK(L::SwimPointOf(0x04, 10.0f, 1.0f, 9.0f, L::kWadeTypeSlime) == L::SwimWay::Swim);          // slime, no damage spell
    CHECK(L::SwimPointOf(0x04, 10.0f, 1.0f, 9.0f, L::kWadeTypeSlime, true) == L::SwimWay::Refused);  // a damaging slime
    CHECK(L::SwimPointOf(0x04, 10.0f, 1.0f, 9.0f, L::kWadeTypeWater, true) == L::SwimWay::Refused);  // a damaging water
    CHECK(L::SwimPointOf(0x04, 10.0f, 1.0f, 9.0f, L::kWadeTypeWater | L::kWadeTypeDarkWater) == L::SwimWay::Refused);  // dark water
    CHECK(L::SwimPointOf(0, 99.0f, 0.0f, 0.0f, 0) == L::SwimWay::Dry);       // no liquid: walked
    // Deep water at a point: the bed more than a body height under the surface (2.03 yd); shallower is waded.
    CHECK(L::SwimDeepPointOf(0x04, 10.0f, 7.0f, L::kWadeTypeWater, 2.03f));
    CHECK(!L::SwimDeepPointOf(0x04, 10.0f, 8.5f, L::kWadeTypeWater, 2.03f));
    CHECK(!L::SwimDeepPointOf(0x04, 10.0f, 7.0f, L::kWadeTypeMagma, 2.03f));  // lava is no swim water
    CHECK(L::SwimDeepPointOf(0x04, 10.0f, 7.0f, L::kWadeTypeSlime, 2.03f));   // a harmless slime swims
    CHECK(!L::SwimDeepPointOf(0x04, 10.0f, 7.0f, L::kWadeTypeSlime, 2.03f, true));  // a damaging one does not
    // A route: every sample wet passes, the wet destination included; lava or a damaging liquid on it refuses.
    std::vector<P> pool = { {0, 0, -1.0f}, {10, 0, -1.0f}, {40, 0, -1.0f} };   // a 40 yd pool, swim z 1 yd under the surface
    auto wetAll = [](float, float, float) { return L::SwimWay::Swim; };
    auto dryAll = [](float, float, float) { return L::SwimWay::Dry; };
    CHECK(!L::PathSwimRefused(pool, pool.size(), wetAll));
    CHECK(!L::PathSwimRefused(pool, pool.size(), dryAll));
    auto lavaAtX = [](float x, float, float) { return x >= 32.5f && x <= 34.5f ? L::SwimWay::Refused : L::SwimWay::Swim; };
    CHECK(L::PathSwimRefused(pool, pool.size(), lavaAtX));
    // A single wet stretch longer than 80 yd refuses; a dry sample within the line breaks the stretch.
    std::vector<P> longLine = { {0, 0, -1.0f}, {100, 0, -1.0f} };
    CHECK(L::SegmentSwimRefused(0, 0, -1.0f, 100, 0, -1.0f, wetAll));
    CHECK(!L::SegmentSwimRefused(0, 0, -1.0f, 60, 0, -1.0f, wetAll));
    auto dryMiddle = [](float x, float, float) { return x > 29.0f && x < 31.0f ? L::SwimWay::Dry : L::SwimWay::Swim; };
    CHECK(!L::SegmentSwimRefused(0, 0, -1.0f, 100, 0, -1.0f, dryMiddle));
    // The state names the first refused sample (the lava case), and counts the samples.
    L::SwimState state;
    CHECK(L::SegmentSwimRefused(0, 0, -1.0f, 40, 0, -1.0f, lavaAtX, &state));
    CHECK(state.decided && state.atX >= 32.5f && state.atX <= 34.5f && state.samples > 20);

    // ---- issue #908: a wet end point of the run's own move, with the swim mode on ----
    // Blackfathom Deeps leg 2's deep pool is a cave WMO liquid, and the module was told a **slime** there while the core gives
    // it a breath bar and applies no slime damage (Player.cpp's slime branch is commented out): the old flags test read the
    // slime material as a hazard, so every sample of the run's route refused and the move answered "unreachable ... crosses
    // or ends in liquid". A pool the core gives no type flag at all (a liquid type with no record) was refused the same way.
    CHECK(L::SwimWaterOf(0, false));                                 // NEW: a liquid with no type flag is water
    CHECK(L::SwimWaterOf(L::kWadeTypeWater, false) && L::SwimWaterOf(L::kWadeTypeOcean, false));
    CHECK(L::SwimWaterOf(L::kWadeTypeSlime, false));                 // NEW: the cave pool's slime material, no damage spell
    CHECK(!L::SwimWaterOf(L::kWadeTypeSlime, true));                 // a slime that names a damage spell
    CHECK(!L::SwimWaterOf(L::kWadeTypeMagma, false) && !L::SwimWaterOf(L::kWadeTypeDarkWater, false));
    // The wet destination of a run move: the point must lie in the liquid, not merely over it (ABOVE_WATER, a bridge across
    // the pool): only an in-liquid point takes the swim move's rule and its exemption from the 80-yd wet-stretch cap.
    CHECK(!L::WetTargetOf(0x01, 0, false));                          // above the surface: a land target, the cap stays
    CHECK(!L::WetTargetOf(0x01 | 0x10, 0, false));                   // above the surface over an ocean floor
    CHECK(!L::WetTargetOf(0, 0, false));                             // no liquid at all
    CHECK(L::WetTargetOf(0x02, 0, false));                           // in the shallows, walking
    CHECK(L::WetTargetOf(0x04, 0, false) && L::WetTargetOf(0x08 | 0x10, 0, false));
    CHECK(L::WetTargetOf(0x08, L::kWadeTypeSlime, false));          // the cave pool's slime material, no damage spell
    CHECK(!L::WetTargetOf(0x08, L::kWadeTypeMagma, false));          // a hazard is no swim target, wet or not
    CHECK(!L::WetTargetOf(0x08, 0, true));                           // a damaging liquid either
    CHECK(L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, 0) == L::SwimWay::Swim);   // NEW: today Refused
    CHECK(L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, L::kWadeTypeSlime) == L::SwimWay::Swim);      // NEW: today Refused
    CHECK(L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, L::kWadeTypeSlime, true) == L::SwimWay::Refused);
    CHECK(L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, L::kWadeTypeWater) == L::SwimWay::Swim);
    CHECK(L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, L::kWadeTypeMagma) == L::SwimWay::Refused);
    CHECK(L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, L::kWadeTypeDarkWater) == L::SwimWay::Refused);
    // The surface goal: the pool is 6.5 yd deep, so the row on its floor swims at the surface; an untyped liquid used to give
    // no goal at all and the bot walked to the floor.
    CHECK(L::SwimDeepPointOf(0x08, -31.3f, -37.8f, 0, 2.03f));       // NEW: today false
    CHECK(L::SwimDeepPointOf(0x08, -31.3f, -37.8f, L::kWadeTypeSlime, 2.03f));   // NEW: today false
    CHECK(L::SwimDeepPointOf(0x08, -31.3f, -37.8f, L::kWadeTypeWater, 2.03f));
    CHECK(!L::SwimDeepPointOf(0x08, -31.3f, -37.8f, L::kWadeTypeDarkWater, 2.03f));
    CHECK(!L::SwimDeepPointOf(0x08, -31.3f, -30.8f, 0, 2.03f));      // 0.5 yd deep: a wade, no surface goal
    // The route to the wet row: every sample untyped water passes (the lead's way and a member's way, one rule).
    auto untyped = [](float, float, float) { return L::SwimPointOf(0x08, -31.3f, -37.8f, -35.7f, 0); };
    std::vector<P> wetRow = { {0, 0, -1.0f}, {10, 0, -1.0f} };
    CHECK(!L::PathSwimRefused(wetRow, wetRow.size(), untyped));      // NEW: today the reader answers Refused
    auto untypedLava = [](float x, float, float) { return x >= 3.0f && x <= 6.0f ? L::SwimWay::Refused : L::SwimWay::Swim; };
    CHECK(L::PathSwimRefused(wetRow, wetRow.size(), untypedLava));   // lava on the way: refused
    // The permission, both ways on the same hop: the run's own move with the knob on swims to a wet end; the knob off and a
    // player's typed move keep the dry rule (the RFC pause).
    bool const swimOn = DR::MoveMaySwim(true, true, true);
    CHECK(swimOn && !L::PathSwimRefused(wetRow, wetRow.size(), untyped));
    CHECK(!DR::MoveMaySwim(true, true, false) && L::PathPrefixRefused(wetRow, wetRow.size(), wetStrip));
    CHECK(!DR::MoveMaySwim(false, true, true) && L::PathPrefixRefused(wetRow, wetRow.size(), wetStrip));
    CHECK(!DR::MoveMaySwim(true, false, true) && L::PathPrefixRefused(wetRow, wetRow.size(), wetStrip));

    // ---- issue #908, lead decision 2: a pull approach may end at a wet stand with the swim mode on ----
    // The pool floor under a pull row and the water surface above it: the stand is on its floor and wet.
    float const standX = -726.5f, standY = -118.3f, standZ = -35.7f;
    auto floorAt = [](float, float, float) { return -35.7f; };
    auto wetAt = [](float, float, float z) { return z <= -31.3f; };
    DR::Facts poolFacts;
    poolFacts.pointFloorZ = floorAt;
    poolFacts.pointLiquid = wetAt;
    poolFacts.pointSwimWater = wetAt;
    CHECK(!DR::SkipLandingDry(poolFacts, standX, standY, standZ));   // the dry rule: a wet stand is no landing
    CHECK(!DR::SkipLandingOk(poolFacts, standX, standY, standZ));    // ... and with the knob off nothing changes
    poolFacts.swim = true;
    CHECK(DR::SkipLandingOk(poolFacts, standX, standY, standZ));     // NEW: water on its floor is a landing
    CHECK(!DR::SkipLandingDry(poolFacts, standX, standY, standZ));   // the dry rule itself is unchanged
    // Lava, dark water and a damaging liquid are no landing (the glue's swim read is false there), and an unread point is none either.
    DR::Facts lavaFacts = poolFacts;
    lavaFacts.pointSwimWater = [](float, float, float) { return false; };
    CHECK(!DR::SkipLandingOk(lavaFacts, standX, standY, standZ));
    DR::Facts unreadFacts = poolFacts;
    unreadFacts.pointSwimWater = nullptr;
    CHECK(!DR::SkipLandingOk(unreadFacts, standX, standY, standZ));
    // Off its floor: no landing, swim mode or not.
    DR::Facts ledgeFacts = poolFacts;
    ledgeFacts.pointFloorZ = [](float, float, float) { return -50.0f; };
    CHECK(!DR::SkipLandingOk(ledgeFacts, standX, standY, standZ));

    // ---- D1 (#908 live step 291): a run move to a wet point walks its land and swims the rest, however long ----
    // A 130 yd route: 20 yd of dry land, then 110 yd across the pool to the point. The straight-swim line's 80 yd cap refuses
    // it; the run's own move to a wet point (DungeonRunSwim) must not: the plan's route and the order's distance cap bound it.
    std::vector<P> longSwim = { {0, 0, 0}, {20, 0, 0}, {130, 0, -3} };
    auto wetOnly = [](float, float, float) { return L::SwimWay::Swim; };
    auto landThenWet = [](float x, float, float) { return x < 20.0f ? L::SwimWay::Dry : L::SwimWay::Swim; };
    auto wadeDry = [](float, float, float) { return L::WadeWay::Dry; };
    CHECK(L::SegmentSwimRefused(0, 0, 0, 130, 0, -3, wetOnly));     // the old rule: 130 yd of water > kSwimMaxLineYd
    L::SwimState longState;
    L::RunWetPart part = L::RunWetPart::None;
    CHECK(!L::RunMoveToWetRefused(longSwim, longSwim.size(), wadeDry, landThenWet, &longState, &part));
    CHECK(part == L::RunWetPart::None && longState.longestWetYd > L::kSwimMaxLineYd);   // swum, and it was a long swim
    CHECK(!L::SegmentRunMoveToWetRefused(0, 0, 0, 130, 0, -3, wadeDry, landThenWet));
    // A hazard in the swim part refuses there and says so.
    auto lavaMid = [](float x, float, float)
    {
        if (x > 70.0f && x < 72.0f)
            return L::SwimWay::Refused;
        return x < 20.0f ? L::SwimWay::Dry : L::SwimWay::Swim;
    };
    L::SwimState lavaState;
    part = L::RunWetPart::None;
    CHECK(L::RunMoveToWetRefused(longSwim, longSwim.size(), wadeDry, lavaMid, &lavaState, &part));
    CHECK(part == L::RunWetPart::Water && lavaState.decided && lavaState.atX > 70.0f && lavaState.atX < 72.0f);
    // A land part the run does not wade refuses on the walk.
    auto deepRiver = [](float x, float, float) { return x > 5.0f && x < 10.0f ? L::WadeWay::Refused : L::WadeWay::Dry; };
    L::SwimState landState;
    part = L::RunWetPart::None;
    CHECK(L::RunMoveToWetRefused(longSwim, longSwim.size(), deepRiver, landThenWet, &landState, &part));
    CHECK(part == L::RunWetPart::Land && landState.atX > 5.0f && landState.atX < 10.0f);
    // A hazard exactly on a wet destination (the goal itself) is refused by the caller's SwimPointOnMap, not this route rule;
    // here the swim part must still catch it (the sample at the end).
    auto lavaEnd = [](float x, float, float) { return x >= 129.0f ? L::SwimWay::Refused : L::SwimWay::Swim; };
    part = L::RunWetPart::None;
    CHECK(L::SegmentRunMoveToWetRefused(0, 0, 0, 130, 0, -3, wadeDry, lavaEnd, nullptr, &part));
    CHECK(part == L::RunWetPart::Water);

    // ---- D3 (#908 live step 242): a teleport landing in non-damaging water with the swim mode on ----
    CHECK(DR::TeleportLandingLiquidOk(false, false, false, false, false));       // dry, swim off: a landing
    CHECK(!DR::TeleportLandingLiquidOk(false, true, false, true, false));        // swim off: the old dry rule refuses water
    CHECK(DR::TeleportLandingLiquidOk(true, true, false, true, false));          // water at the point, dry at the landing height
    CHECK(DR::TeleportLandingLiquidOk(true, true, true, true, true));            // the pool: water at both
    CHECK(DR::TeleportLandingLiquidOk(true, false, false, false, false));        // dry stays a landing
    CHECK(!DR::TeleportLandingLiquidOk(true, true, false, false, false));        // a damaging liquid at the point
    CHECK(!DR::TeleportLandingLiquidOk(true, false, true, false, false));        // ... or at the landing height

    if (failures)
        return 1;
    std::printf("RESULT: PASS (test_run_liquid)\n");
    return 0;
}
