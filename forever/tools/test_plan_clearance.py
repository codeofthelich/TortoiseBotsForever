#!/usr/bin/env python3
"""Unit test for plan_clearance.clearance_errors on a tiny synthetic plan whose answers are known (no map data needed)."""
import contextlib
import io
import os
import sys
import unittest
import warnings

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plan_clearance as PC  # noqa: E402

SPAWNS = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0), dict(guid=2, entry=102, x=100.0, y=0.0, z=0.0, move=0, path=0),
          dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7)]
PATHS = {7: [(50.0, -30.0, 0.0), (50.0, 30.0, 0.0)]}


def row(kind, x, y, flags=0, z=0.0):
    return dict(kind=kind, x=x, y=y, z=z, flags=flags)


def unit(seq, idx, entry, x, y, z=0.0):
    return dict(leg=0, seq=seq, idx=idx, entry=entry, x=x, y=y, z=z)


def run(steps, units, spawns=SPAWNS, **kw):
    kw.setdefault('unpulled_lanes', True)
    kw.setdefault('walk_yd', 15.0)
    paths = {k: v for k, v in PATHS.items() if any(sp['path'] == k for sp in spawns)}
    return PC.clearance_errors(steps, units, 0, spawn_data=(spawns, paths), **kw)


def plan(pull_first):
    if not pull_first:
        steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('move', 5.0, -5.0), (0, 2): row('move', 40.0, 20.0),
                 (0, 3): row('pull', 100.0, 0.0, 8192)}
        return steps, [unit(3, 0, 102, 100.0, 0.0)]
    # pack 1 and the patroller are pulled by an earlier row of the plan
    steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('pull', 0.0, 0.0), (0, 2): row('pull', 50.0, -30.0),
             (0, 3): row('move', 5.0, -5.0), (0, 4): row('move', 40.0, 20.0), (0, 5): row('rest', 40.0, 20.0, 1048576),
             (0, 6): row('pull', 100.0, 0.0, 8192)}
    return steps, [unit(1, 0, 101, 0.0, 0.0), unit(2, 0, 103, 50.0, -30.0), unit(6, 0, 102, 100.0, 0.0)]


class PlanClearance(unittest.TestCase):
    def test_walk_and_stand_findings(self):
        errs = run(*plan(False))
        self.assertTrue(any('seq 1 walk' in e and 'living 101 1 ' in e for e in errs), errs)
        self.assertTrue(any('seq 2 stand' in e and 'lane 7' in e for e in errs), errs)
        self.assertFalse(any('102 2' in e for e in errs), 'the stand pull\'s own pack was held to the stand rule')

    def test_nothing_after_pulls(self):
        self.assertEqual(run(*plan(True)), [])

    def test_waivers(self):
        steps, units = plan(False)
        errs = run(steps, units, waive={(0, 2, 'lane', 7): (9.0, 't'), (0, 1, 'pack', 1): (4.0, 't')})
        self.assertFalse(any('lane 7' in e and 'seq 2 stand' in e for e in errs) or any('seq 1 walk' in e and '101' in e for e in errs), errs)
        errs = run(steps, units, waive={(0, 2, 'lane', 7): (11.0, 't')})
        self.assertTrue(any('seq 2 stand' in e and 'lane 7' in e for e in errs), 'a waiver over the distance hid the finding')

    def test_other_storey_is_ignored(self):
        steps, units = plan(False)
        up = {k: dict(v, z=50.0) for k, v in steps.items()}
        errs = run(up, units)
        self.assertFalse(any('living 101 1 ' in e for e in errs), errs)

    def test_walk_into_plain_pull(self):
        # the party walks from (60, 0) straight to a plain pull of pack 2 at (100, 0); pack 1 is far, the lane 7 at x=50 is crossed
        steps = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 0.0)}
        units = [unit(1, 0, 102, 100.0, 0.0)]
        errs = run(steps, units)
        self.assertFalse(any('102 2' in e for e in errs), 'a plain pull\'s own pack was held to the walk rule')
        # the same pull reached from across the living lane: the walk INTO the pull is sampled and finds the lane
        steps = {(0, 0): row('move', 40.0, 0.0), (0, 1): row('pull', 100.0, 0.0)}
        errs = run(steps, units)
        self.assertTrue(any('seq 1 walk into pull' in e and 'lane 7' in e for e in errs), errs)
        # a pack on the way (not the pull's own) is found too
        steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('pull', 0.0, 20.0)}
        spawns = SPAWNS + [dict(guid=4, entry=104, x=0.0, y=40.0, z=0.0, move=0, path=0)]
        errs = run(steps, [unit(1, 0, 104, 0.0, 20.0)], spawns=spawns)
        self.assertTrue(any('walk into pull' in e and 'living 104' in e for e in errs), errs)


class Rules(unittest.TestCase):
    P0 = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)]

    def test_unowned_units_are_always_alive(self):
        # no row pulls spawn 1: every walk past it is a finding, early and late
        steps = {(0, 0): row('move', -50.0, 5.0), (0, 1): row('move', 50.0, 5.0), (0, 40): row('move', -50.0, 6.0)}
        errs = run(steps, [], spawns=self.P0)
        self.assertEqual([e.split(' walk')[0] for e in errs], ['leg 0 seq 1', 'leg 0 seq 40'], errs)

    def test_unpulled_lanes_only_when_asked(self):
        steps = {(0, 0): row('move', 40.0, 0.0), (0, 1): row('move', 60.0, 0.0)}
        self.assertTrue(run(steps, [], unpulled_lanes=True))
        self.assertEqual(run(steps, [], unpulled_lanes=False), [])   # no error, but see the warning test below
        # a lane whose patroller a row pulls is always checked
        steps = {(0, 0): row('move', 40.0, 0.0), (0, 1): row('move', 60.0, 0.0), (0, 2): row('rest', 60.0, 90.0, 1048576), (0, 3): row('move', 200.0, 90.0), (0, 30): row('pull', 50.0, -30.0)}
        errs = run(steps, [unit(30, 0, 103, 50.0, -30.0)], unpulled_lanes=False)
        self.assertTrue(any('seq 1 walk' in e and 'lane 7' in e for e in errs), errs)

    def test_unpulled_lane_near_a_rest_is_a_warning(self):
        # the dire_maul_north case: a patrol no row pulls, a rest 2.7 yd from its lane: no error, one warning
        spawns = [dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7)]
        steps = {(0, 0): row('move', 52.7, 0.0), (0, 1): row('rest', 52.7, 0.0, 1048576)}
        errs, warns = PC.clearance(steps, [], 0, spawn_data=(spawns, PATHS))
        self.assertEqual(errs, [])
        self.assertTrue(any('seq 1 rest' in w and 'lane 7' in w and '2.7 yd' in w and 'UNPULLED' in w for w in warns), warns)
        self.assertEqual(PC.clearance_errors(steps, [], 0, spawn_data=(spawns, PATHS)), [])
        errs, warns = PC.clearance(steps, [], 0, spawn_data=(spawns, PATHS), unpulled_lanes=True)
        self.assertTrue(errs and not warns)
        import io
        out = io.StringIO()
        PC.print_warnings(['x lane 7'], out)
        self.assertIn('WARNING plan_clearance: x lane 7', out.getvalue())

    def test_death_row_boundary(self):
        # spawn 1 is pulled by row 5: a walk at row 3 counts it (row 4 leads into the pull: its own unit), walks at 6 and 7 do not
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 3): row('move', 0.0, 5.0), (0, 4): row('rest', 0.0, 40.0, 1048576), (0, 5): row('move', 60.0, 0.0),
                 (0, 6): row('pull', 100.0, 0.0), (0, 7): row('move', 5.0, 0.0), (0, 8): row('move', 0.0, 5.0)}
        spawns = self.P0 + [dict(guid=2, entry=102, x=100.0, y=0.0, z=0.0, move=0, path=0)]
        errs = run(steps, [unit(6, 0, 101, 0.0, 0.0)], spawns=spawns)
        self.assertTrue(any('seq 3 walk' in e and 'living 101 1 ' in e for e in errs), errs)
        self.assertFalse(any(('seq 7 ' in e or 'seq 8 ' in e) and '101 1 ' in e for e in errs), errs)

    def test_lane_on_another_storey_and_lane_approach(self):
        lane_spawn = [dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7)]
        steps = {(0, 0): row('move', 40.0, 0.0, z=40.0), (0, 1): row('move', 60.0, 0.0, z=40.0)}
        self.assertEqual(run(steps, [], spawns=lane_spawn), [])      # 40 yd above the lane
        steps = {(0, 0): row('move', 40.0, 0.0), (0, 1): row('move', 60.0, 0.0), (0, 2): row('rest', 80.0, 90.0, 1048576), (0, 3): row('move', 200.0, 90.0), (0, 4): row('pull', 50.0, -30.0)}
        units = [unit(4, 0, 103, 50.0, -30.0)]
        self.assertTrue(any('seq 1 walk' in e and 'lane 7' in e for e in run(steps, units, spawns=lane_spawn)))   # the lane's patroller is pulled later
        steps = {(0, 0): row('move', 40.0, 0.0), (0, 1): row('move', 60.0, 0.0), (0, 2): row('pull', 50.0, -30.0)}
        self.assertEqual(run(steps, [unit(2, 0, 103, 50.0, -30.0)], spawns=lane_spawn), [])   # the approach may cross its own pull's lane

    def test_exact_distance_not_samples(self):
        # a 2000 yd walk along y=9.6 past a pack at the origin: found; at 10.4 yd: not
        for y, found in ((9.6, True), (10.4, False)):
            steps = {(0, 0): row('move', -1000.0, y), (0, 1): row('move', 1000.0, y)}
            errs = run(steps, [], spawns=self.P0, walk_yd=10.0)
            self.assertEqual(bool(errs), found, (y, errs))
            if found:
                self.assertIn('9.6 yd', errs[0])

    def test_first_hop_point_is_the_party(self):
        steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('move', 40.0, 60.0)}
        # the hop's own first point is far from the party's spot (0, 60); the walk still starts there and passes the pack at 0, 0 + 5
        hops = {(0, 1): [(40.0, 60.0, 0.0), (40.0, 60.0, 0.0)]}
        spawns = [dict(guid=1, entry=101, x=20.0, y=60.0, z=0.0, move=0, path=0)]
        errs = run(steps, [], spawns=spawns, hops=hops)
        self.assertTrue(any('seq 1 walk' in e and '0.0 yd' in e for e in errs), errs)

    def test_wander_distance_is_taken_off(self):
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 30.0, 40.0)}
        near = [dict(guid=1, entry=101, x=15.0, y=52.0, z=0.0, move=1, path=0, wander=0.0)]
        self.assertEqual(run(steps, [], spawns=near, walk_yd=10.0), [])
        near[0]['wander'] = 5.0
        self.assertTrue(run(steps, [], spawns=near, walk_yd=10.0))

    def test_rest_row_is_checked_and_is_never_a_stand(self):
        spawns = self.P0 + [dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7)]
        steps = {(0, 0): row('move', 52.7, 0.0), (0, 1): row('rest', 52.7, 0.0, 1048576)}
        errs = run(steps, [], spawns=spawns)
        self.assertTrue(any('seq 1 rest' in e and 'lane 7' in e and '2.7 yd' in e for e in errs), errs)
        # a rest right before a stand pull does not become the stand: the live runner takes the immediately preceding plain move
        steps[(0, 2)] = row('pull', 200.0, 0.0, 8192)
        errs = run(steps, [unit(2, 0, 104, 200.0, 0.0)], spawns=spawns)
        self.assertTrue(any('seq 1 rest' in e for e in errs), errs)
        self.assertFalse(any('stand' in e for e in errs), errs)

    def test_boss_row_between_is_no_stand(self):
        steps = {(0, 0): row('move', 40.0, 10.0), (0, 1): row('boss', 40.0, 10.0), (0, 2): row('pull', 100.0, 0.0, 8192)}
        errs = run(steps, [unit(2, 0, 102, 100.0, 0.0)])
        self.assertFalse(any('stand' in e for e in errs), errs)

    def test_roaming_patroller_is_matched_where_it_was_seen(self):
        spawns = [dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7)]
        owner, _ = PC.owners_of([unit(2, 0, 103, 52.0, 20.0)], spawns, PATHS, 15.0)
        self.assertEqual(owner, {3: (0, 2)})
        owner, _ = PC.owners_of([unit(2, 0, 103, 90.0, 20.0)], spawns, PATHS, 15.0)
        self.assertEqual(owner, {})


class Round4(unittest.TestCase):
    PACK = dict(guid=1, entry=101, x=100.0, y=0.0, z=0.0, move=0, path=0)

    def clr(self, steps, units, spawns, **kw):
        return PC.clearance(steps, units, 0, spawn_data=(spawns, {}), **kw)

    def joiner(self, y, z=0.0):
        return dict(guid=2, entry=102, x=100.0, y=y, z=z, move=0, path=0)

    def test_joiner_on_the_walk_in_is_an_error(self):
        # pack at (100, 0), an unlisted joiner at (100, 14), the party walks (100, 40) -> plain pull (100, 0) straight through it
        steps = {(0, 0): row('move', 100.0, 40.0), (0, 1): row('pull', 100.0, 0.0)}
        errs, warns = self.clr(steps, [unit(1, 0, 101, 100.0, 0.0)], [self.PACK, self.joiner(14.0)])
        self.assertTrue(any('seq 1 walk into pull' in e and 'living 102 2' in e and '0.0 yd' in e for e in errs), errs)
        self.assertTrue(any('seq 1 pull' in e and 'joins the fight' in e and '14.0 yd' in e for e in errs), errs)

    def test_joiner_tiers_and_storeys(self):
        steps = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 0.0)}
        units = [unit(1, 0, 101, 100.0, 0.0)]
        for y, kind in ((16.0, 'error'), (17.0, 'warning'), (24.0, 'warning'), (26.0, None)):
            errs, warns = self.clr(steps, units, [self.PACK, self.joiner(y)])
            j = lambda L: [x for x in L if 'seq 1 pull' in x and 'fight' in x]
            self.assertEqual((bool(j(errs)), bool(j(warns))), (kind == 'error', kind == 'warning'), (y, errs, warns))
        errs, warns = self.clr(steps, units, [self.PACK, self.joiner(14.0, z=30.0)])   # 3D: another storey does not join
        self.assertFalse([x for x in errs + warns if 'fight' in x], errs + warns)

    def test_joiner_is_dead_only_after_its_own_row(self):
        steps = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 0.0), (0, 2): row('pull', 100.0, 12.0), (0, 3): row('pull', 100.0, 0.0)}
        spawns = [self.PACK, self.joiner(12.0), dict(self.PACK, guid=3, entry=103)]
        units = [unit(1, 0, 101, 100.0, 0.0), unit(2, 0, 102, 100.0, 12.0), unit(3, 0, 103, 100.0, 0.0)]
        errs, _ = self.clr(steps, units, spawns)
        # row 1 pulls the pack with the joiner (pulled by row 2) alive: an error on row 1; row 2 has 103 (row 3) alive: an error there
        self.assertTrue(any('seq 1 pull' in e and 'living 102 2' in e for e in errs), errs)
        self.assertFalse(any('seq 3 pull' in e and 'living 102 2' in e for e in errs), errs)   # dead after its own row 2

    def test_walk_through_a_pack_pulled_twelve_rows_later_is_an_error(self):
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 0.0, 5.0), (0, 2): row('rest', 0.0, 5.0, 1048576)}
        steps.update({(0, 3 + k): row('move', 300.0 + k, 300.0) for k in range(10)})
        steps[(0, 13)] = row('pull', 0.0, 0.0)
        spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)]
        errs, _ = self.clr(steps, [unit(13, 0, 101, 0.0, 0.0)], spawns)
        self.assertTrue(any('seq 1 walk' in e and 'living 101 1' in e for e in errs), errs)

    def test_the_approach_may_pass_its_own_pull(self):
        # the last move into a plain pull may pass its own units
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 0.0, 40.0), (0, 2): row('move', 0.0, 5.0), (0, 3): row('pull', 0.0, 0.0)}
        spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)]
        errs, warns = self.clr(steps, [unit(3, 0, 101, 0.0, 0.0)], spawns)
        self.assertEqual(errs, [], errs)

    def test_walk_tiers(self):
        spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)]
        for y, want in ((5.0, 'e'), (12.0, 'w'), (16.0, '')):
            steps = {(0, 0): row('move', -50.0, y), (0, 1): row('move', 50.0, y)}
            errs, warns = self.clr(steps, [], spawns)
            self.assertEqual(('e' if errs else '') or ('w' if warns else ''), want, (y, errs, warns))

    def test_stand_stays_an_error_at_25(self):
        spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0), dict(guid=2, entry=102, x=500.0, y=0.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', 0.0, 20.0), (0, 1): row('pull', 500.0, 0.0, 8192)}
        errs, _ = self.clr(steps, [unit(1, 0, 102, 500.0, 0.0)], spawns)
        self.assertTrue(any('stand' in e and '20.0 yd' in e for e in errs), errs)


class CodexRound(unittest.TestCase):
    def test_sloped_walk_is_clipped_not_dropped(self):
        spawns = [dict(guid=1, entry=101, x=10.0, y=0.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): row('move', 10.0, 0.0, z=10.0)}
        steps[(0, 0)]['z'] = 0.0
        errs, _ = PC.clearance(steps, [], 0, spawn_data=(spawns, {}))
        self.assertTrue(errs and '2.0 yd' in errs[0], errs)   # at x=8 (z=8) the walk is within 8 yd in height and 2 yd away in XY
        # a lane crossed on a ramp: height-feasible part only
        lane = {7: [(5.0, -20.0, 0.0), (5.0, 20.0, 0.0)]}
        sp = [dict(guid=3, entry=103, x=5.0, y=-20.0, z=0.0, move=1, path=7)]
        errs, warns = PC.clearance(steps, [], 0, spawn_data=(sp, lane), unpulled_lanes=True)
        self.assertTrue(any('lane 7' in e for e in errs), errs)
        high = {(0, 0): row('move', 0.0, 0.0, z=30.0), (0, 1): row('move', 10.0, 0.0, z=40.0)}
        self.assertEqual(PC.clearance(high, [], 0, spawn_data=(sp, lane), unpulled_lanes=True)[0], [])   # 30+ yd above: another floor

    def test_ownership_is_3d_whatever_the_spawn_order(self):
        low = dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)
        up = dict(guid=2, entry=101, x=0.0, y=0.0, z=20.0, move=0, path=0)
        for spawns in ([low, up], [up, low]):
            owner, _ = PC.owners_of([unit(3, 0, 101, 0.0, 0.0, z=20.0)], spawns)
            self.assertEqual(owner, {2: (0, 3)}, spawns)

    def test_patrol_near_the_fight_is_a_joiner(self):
        # a stand pull 40 yd from the party; an unrelated living patrol passes 10 yd from the target
        lane = {7: [(100.0, 10.0, 0.0), (140.0, 10.0, 0.0)]}
        spawns = [dict(guid=1, entry=101, x=100.0, y=0.0, z=0.0, move=0, path=0), dict(guid=3, entry=103, x=100.0, y=10.0, z=0.0, move=1, path=7)]
        steps = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 0.0, 8192), (0, 5): row('pull', 300.0, 300.0)}
        units = [unit(1, 0, 101, 100.0, 0.0), unit(5, 0, 103, 120.0, 10.0)]
        errs, warns = PC.clearance(steps, units, 0, spawn_data=(spawns, lane))
        self.assertTrue(any('seq 1 pull' in e and 'lane 7' in e and 'joins' in e for e in errs), errs)
        # the lane's own patroller pulled by this row (the last on it): exempt
        units = [unit(1, 0, 101, 100.0, 0.0), unit(1, 1, 103, 100.0, 10.0)]
        errs, _ = PC.clearance(steps, units, 0, spawn_data=(spawns, lane))
        self.assertFalse([e for e in errs if 'lane 7' in e and 'seq 1 pull' in e], errs)
        # a second living patroller pulled later keeps lane 7 alive after seq 1, and row 1 no longer owns the lane: B still walks it
        # and can join the fight there
        spawns.append(dict(guid=4, entry=103, x=120.0, y=10.0, z=0.0, move=1, path=7))
        steps[(0, 3)] = row('move', 110.0, 10.0)
        steps[(0, 4)] = row('move', 200.0, 200.0)
        units.append(unit(5, 0, 103, 120.0, 10.0))
        errs, _ = PC.clearance(steps, units, 0, spawn_data=(spawns, lane))
        self.assertTrue([e for e in errs if 'lane 7' in e and 'seq 1 pull' in e and 'joins' in e], errs)
        self.assertTrue([e for e in errs if 'lane 7' in e and 'seq 3 walk' in e], errs)


class Approach(unittest.TestCase):
    PACK = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)]

    def test_chain_of_moves_passes_a_pack_pulled_on_the_thirteenth_row(self):
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 0.0, 3.0)}   # passes 3 yd from the pack, 11 more moves follow
        steps.update({(0, 2 + k): row('move', 200.0 + k, 40.0) for k in range(11)})
        steps[(0, 13)] = row('pull', 0.0, 0.0)
        errs, _ = PC.clearance(steps, [unit(13, 0, 101, 0.0, 0.0)], 0, spawn_data=(self.PACK, {}))
        self.assertTrue(any('seq 1 walk' in e and '3.0 yd' in e for e in errs), errs)
        self.assertFalse(any('seq 13' in e and 'walk' in e for e in errs), errs)   # the walk into the pull itself is exempt

    def test_last_move_into_a_plain_pull_is_exempt_earlier_moves_are_not(self):
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 0.0, 3.0), (0, 2): row('move', 0.0, 5.0), (0, 3): row('pull', 0.0, 0.0)}
        errs, _ = PC.clearance(steps, [unit(3, 0, 101, 0.0, 0.0)], 0, spawn_data=(self.PACK, {}))
        self.assertTrue(any('seq 1 walk' in e for e in errs), errs)
        self.assertFalse(any('seq 2 ' in e or 'seq 3 ' in e for e in errs if 'walk' in e), errs)

    def test_stand_pull_has_no_exemption(self):
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 0.0, 8.0), (0, 2): row('pull', 0.0, 0.0, 8192)}
        errs, _ = PC.clearance(steps, [unit(2, 0, 101, 0.0, 0.0)], 0, spawn_data=(self.PACK, {}))
        self.assertTrue(any('seq 1 walk' in e and '8.0 yd' in e for e in errs), errs)


class ChangedRows(unittest.TestCase):
    def test_editing_one_move_checks_the_walk_out_of_it(self):
        # three moves; only the middle one is in scope: the walk out of it crosses a living spawn at the unchanged third row
        spawns = [dict(guid=1, entry=101, x=100.0, y=0.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', 0.0, 50.0), (0, 1): row('move', 100.0, 50.0), (0, 2): row('move', 100.0, -50.0)}
        full, _ = PC.clearance(steps, [], 0, spawn_data=(spawns, {}))
        self.assertTrue(any('seq 2 walk' in e for e in full), full)
        errs, _ = PC.clearance(steps, [], 0, spawn_data=(spawns, {}), scope=PC.scope_rows((0, 1, 1)))
        self.assertTrue(any('seq 2 walk' in e for e in errs), errs)     # either end row in scope checks the walk
        errs, _ = PC.clearance(steps, [], 0, spawn_data=(spawns, {}), scope=PC.scope_rows((0, 0, 0)))
        self.assertFalse(any('seq 2 walk' in e for e in errs), errs)    # neither end row in scope
        # and the walk into a plain pull
        steps = {(0, 0): row('move', 100.0, 50.0), (0, 1): row('pull', 100.0, -50.0)}
        errs, _ = PC.clearance(steps, [unit(1, 0, 109, 100.0, -50.0)], 0, spawn_data=(spawns, {}), scope=PC.scope_rows((0, 0, 0)))
        self.assertTrue(any('seq 1 walk into pull' in e for e in errs), errs)

    def test_cli_exit_status(self):
        import subprocess
        cli = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'plan_clearance.py')
        run_cli = lambda *a: subprocess.run([sys.executable, cli, *a], capture_output=True, text=True).returncode
        self.assertEqual(run_cli('ragefire_chasm', '--scope', '0:0-1'), 1)   # unwaived errors
        self.assertEqual(run_cli('ragefire_chasm', '--scope', '0:2-3'), 0)   # warnings only / clean


class Scope(unittest.TestCase):
    def test_scope_rows(self):
        sc = PC.scope_rows(0, (2, 40, 73))
        self.assertTrue(sc((0, 5)) and sc((0, 999)) and sc((2, 40)) and sc((2, 73)))
        self.assertFalse(sc((2, 39)) or sc((2, 74)) or sc((1, 50)))
        spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', -50.0, 5.0), (0, 1): row('move', 50.0, 5.0), (1, 0): row('move', -50.0, 5.0), (1, 1): row('move', 50.0, 5.0)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=(spawns, {}), scope=PC.scope_rows(1))
        self.assertTrue(errs and all(e.startswith('leg 1 ') for e in errs), errs)

    def test_pins_file_and_unused_pins(self):
        import tempfile
        spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0), dict(guid=9, entry=109, x=900.0, y=0.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', -50.0, 5.0), (0, 1): row('move', 50.0, 5.0)}
        with tempfile.NamedTemporaryFile('w', suffix='.tsv', delete=False) as f:
            f.write('# comment\nleg\tseq\tkind\tid\tfloor_yd\tclass\treason\n0\t1\tpack\t1\t4.0\tdeferred\tpulled later\n'
                    '0\t1\tpack\t9\t1.0\tdeferred\tno finding needs this\n')
        pins = PC.load_pins(f.name)
        os.unlink(f.name)
        self.assertEqual(pins[(0, 1, 'pack', 1)], (4.0, 'pulled later'))
        errs, _ = PC.clearance(steps, [], 0, spawn_data=(spawns, {}), waive=pins)
        self.assertEqual(errs, [])                                      # 5 yd pass held by the 4 yd floor
        pins[(0, 1, 'pack', 1)] = (6.0, 'floor over the distance')
        self.assertTrue(PC.clearance(steps, [], 0, spawn_data=(spawns, {}), waive=pins)[0])   # a pin holds only down to its floor
        pins[(0, 1, 'pack', 1)] = (4.0, 'pulled later')
        self.assertEqual(PC.unused_pins(pins, steps, [], 0, spawn_data=(spawns, {})), [(0, 1, 'pack', 9)])

    def test_pins_file_needs_a_reason(self):
        import tempfile
        with tempfile.NamedTemporaryFile('w', suffix='.tsv', delete=False) as f:
            f.write('0\t1\tpack\t1\t4.0\tdeferred\t\n')
        self.assertRaises(ValueError, PC.load_pins, f.name)
        os.unlink(f.name)

    def test_joiner_pin(self):
        spawns = [dict(guid=1, entry=101, x=100.0, y=0.0, z=0.0, move=0, path=0), dict(guid=2, entry=102, x=100.0, y=14.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 0.0)}
        units = [unit(1, 0, 101, 100.0, 0.0)]
        self.assertTrue(PC.clearance(steps, units, 0, spawn_data=(spawns, {}))[0])
        errs, _ = PC.clearance(steps, units, 0, spawn_data=(spawns, {}), waive={(0, 1, 'join', 2): (10.0, 'accepted')})
        self.assertFalse([e for e in errs if 'joins' in e], errs)


class Tbf1061(unittest.TestCase):
    PACK = dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)
    OTHER = dict(guid=2, entry=102, x=100.0, y=0.0, z=0.0, move=0, path=0)

    def test_move_direct_and_hop_exact_walk(self):
        for kind in ('move_direct', 'move_hop_exact'):
            steps = {(0, 0): row('move', -40.0, 3.0), (0, 1): row(kind, 40.0, 3.0)}
            errs = run(steps, [], spawns=[self.PACK])
            self.assertTrue(any('seq 1 walk' in e and '3.0 yd' in e for e in errs), (kind, errs))
        # move_direct updates pos so the move after it walks from (40, 3) to (40, -10) past a pack at (40, -3)
        spawns = [dict(guid=1, entry=101, x=40.0, y=-3.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', 0.0, 3.0), (0, 1): row('move_direct', 40.0, 3.0), (0, 2): row('move', 40.0, -10.0)}
        errs = run(steps, [], spawns=spawns)
        self.assertTrue(any('seq 2 walk' in e and '0.0 yd' in e for e in errs), errs)

    def test_direct_move_judges_the_straight_line_not_the_hops(self):
        # a supplied navmesh walk that curves around pack 1 must not hide it: a direct step walks the straight line over the gap
        for kind in ('move_direct', 'move_hop_exact'):
            steps = {(0, 0): row('move', -40.0, 3.0), (0, 1): row(kind, 40.0, 3.0)}
            hops = {(0, 1): [(-40.0, 3.0, 0.0), (0.0, 30.0, 0.0), (40.0, 3.0, 0.0)]}
            errs = run(steps, [], hops=hops)
            self.assertTrue(any('seq 1 walk' in e and 'living 101 1' in e and '3.0 yd' in e for e in errs), (kind, errs))
        # a plain `move` keeps its navmesh walk: the same detour hides the pack there
        steps = {(0, 0): row('move', -40.0, 3.0), (0, 1): row('move', 40.0, 3.0)}
        self.assertFalse(any('living 101 1' in e for e in run(steps, [], hops={(0, 1): [(-40.0, 3.0, 0.0), (0.0, 30.0, 0.0), (40.0, 3.0, 0.0)]})))

    def test_scoped_pull_checks_approach_and_stand(self):
        spawns = [self.PACK, self.OTHER]
        # pull-only scope (0, 2) re-checks approach move (0, 1) that passes 5 yd from pack 1
        steps = {(0, 0): row('move', 0.0, 40.0), (0, 1): row('move', 0.0, 5.0), (0, 2): row('pull', 100.0, 0.0)}
        units = [unit(2, 0, 102, 100.0, 0.0)]
        errs, _ = PC.clearance(steps, units, 0, spawn_data=(spawns, {}), scope=PC.scope_rows((0, 2, 2)))
        self.assertTrue(any('seq 1 walk' in e and 'living 101 1' in e for e in errs), errs)
        # stand-pull-only scope (0, 2) re-checks stand move (0, 1) within 25 yd of pack 1
        steps[(0, 1)] = row('move', 0.0, 15.0)
        steps[(0, 2)] = row('pull', 100.0, 0.0, 8192)
        errs, _ = PC.clearance(steps, units, 0, spawn_data=(spawns, {}), scope=PC.scope_rows((0, 2, 2)))
        self.assertTrue(any('seq 1 stand' in e and 'living 101 1' in e for e in errs), errs)

    def test_boss_row_walk_and_joiner(self):
        # boss row with own unit: walk into boss past pack 1, and living pack 2 10 yd from boss unit
        spawns = [self.PACK, dict(guid=2, entry=102, x=100.0, y=10.0, z=0.0, move=0, path=0),
                  dict(guid=3, entry=103, x=100.0, y=0.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', -40.0, 3.0), (0, 1): row('boss', 100.0, 0.0)}
        units = [unit(1, 0, 103, 100.0, 0.0)]
        errs, _ = PC.clearance(steps, units, 0, spawn_data=(spawns, {}))
        self.assertTrue(any('seq 1 walk into boss' in e and 'living 101 1' in e for e in errs), errs)
        self.assertTrue(any('seq 1' in e and 'living 102 2' in e and 'joins the fight' in e for e in errs), errs)
        # boss row with NO unit rows uses the boss row's own (x, y, z) for joiner checks
        errs2, _ = PC.clearance({(0, 0): row('move', 140.0, 0.0), (0, 1): row('boss', 100.0, 0.0)}, [], 0, spawn_data=([spawns[1]], {}))
        self.assertTrue(any('seq 1' in e and 'living 102 2' in e and 'joins the fight' in e for e in errs2), errs2)

    def test_boss_row_without_unit_rows_owns_its_boss(self):
        # the shipped Sunken Temple shape: a boss spawn 6.7 yd off its row's point and no unit row for him
        boss = dict(guid=1, entry=8580, x=6.5, y=1.6, z=0.0, move=1, path=0)
        stranger = dict(guid=2, entry=8581, x=0.0, y=-12.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 40.0, 40.0), (0, 1): dict(row('boss', 0.0, 0.0), entry=8580),
                 (0, 2): row('move', 6.5, 1.6)}
        errs, warns = PC.clearance(steps, [], 0, spawn_data=([boss, stranger], {}))
        # not a joiner in his own fight, not a hazard on the approach, and dead for the row that walks over his spot
        self.assertFalse([e for e in errs + warns if '8580' in e], errs + warns)
        self.assertTrue(any('seq 1' in e and 'living 8581 2' in e and 'joins' in e for e in errs), errs)
        # an add the row kills first (`entries`) is owned too
        boss2 = dict(guid=3, entry=8582, x=4.0, y=-4.0, z=0.0, move=0, path=0)
        steps2 = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580, entries='8582')}
        self.assertFalse(any('8582' in e for e in PC.clearance(steps2, [], 0, spawn_data=([boss, boss2], {}))[0]))
        # a unit row names the boss's spawn: another spawn of the same entry stays a living joiner
        own_boss = dict(guid=6, entry=8580, x=0.0, y=0.0, z=0.0, move=0, path=0)
        near_twin = dict(guid=5, entry=8580, x=2.0, y=0.0, z=0.0, move=0, path=0)
        steps3 = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580)}
        errs3, _ = PC.clearance(steps3, [unit(0, 0, 8580, 0.0, 0.0)], 0, spawn_data=([near_twin, own_boss], {}))
        self.assertTrue(any('living 8580 5' in e and 'joins the fight' in e for e in errs3), errs3)
        # a repeated primary entry in `entries` claims no second spawn
        boss4 = dict(guid=8, entry=8580, x=0.0, y=0.0, z=0.0, move=0, path=0)
        twin4 = dict(guid=7, entry=8580, x=4.0, y=0.0, z=0.0, move=0, path=0)
        steps4 = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580, entries='8580')}
        errs4, _ = PC.clearance(steps4, [], 0, spawn_data=([boss4, twin4], {}))
        self.assertTrue(any('living 8580 7' in e and 'joins the fight' in e for e in errs4), errs4)

    def test_stand_boss_fallback_walk_is_checked(self):
        # a pack 30 yd from the stand (past the 25 yd stand rule) and on the boss' fallback hop from the stand
        pack = dict(guid=1, entry=101, x=0.0, y=30.0, z=0.0, move=0, path=0)
        boss = dict(guid=2, entry=110, x=0.0, y=60.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): dict(row('boss', 0.0, 60.0, 8192), entry=110)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([pack, boss], {}))
        self.assertTrue(any('seq 1 walk into boss' in e and 'living 101 1' in e for e in errs), errs)
        self.assertFalse(any('stand' in e for e in errs), errs)   # outside the 25 yd stand rule

    def test_walk_after_a_stand_boss_starts_from_either_origin(self):
        # stand at (0,0), an out-of-sight boss at (100,0): the next walk may leave from the boss spot, crossing the pack at (50,50)
        pack = dict(guid=1, entry=101, x=50.0, y=50.0, z=0.0, move=0, path=0)
        boss = dict(guid=2, entry=110, x=100.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): dict(row('boss', 100.0, 0.0, 8192), entry=110),
                 (0, 2): row('move', 0.0, 100.0)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([pack, boss], {}))
        self.assertTrue(any('seq 2 walk' in e and 'living 101 1' in e and '0.0 yd' in e for e in errs), errs)

    def test_stand_departure_from_the_row_point_walks_the_supplied_hops(self):
        # after a stand boss the party may leave from the boss point (TbRunFactsPure.h reads a navmesh path from the lead bot there):
        # a next move back to the stand makes the stand-side line empty, so only that departure is walked, and it must be its hops
        pack = dict(guid=1, entry=101, x=50.0, y=50.0, z=0.0, move=0, path=0)
        boss = dict(guid=2, entry=110, x=100.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): dict(row('boss', 100.0, 0.0, 8192), entry=110),
                 (0, 2): row('move', 0.0, 0.0)}
        straight, _ = PC.clearance(steps, [], 0, spawn_data=([pack, boss], {}))
        self.assertFalse(any('living 101 1' in e for e in straight), straight)   # the straight line back passes 50 yd away
        hops = {(0, 2): [(100.0, 0.0, 0.0), (50.0, 50.0, 0.0), (0.0, 0.0, 0.0)]}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([pack, boss], {}), hops=hops)
        self.assertTrue(any('seq 2 walk' in e and 'living 101 1' in e and '0.0 yd' in e for e in errs), errs)
        # the same departure into a plain pull right after the stand row (walk into pull)
        steps2 = {(0, 0): row('move', 0.0, 0.0), (0, 1): dict(row('boss', 100.0, 0.0, 8192), entry=110),
                  (0, 2): row('pull', 0.0, 0.0)}
        errs2, _ = PC.clearance(steps2, [], 0, spawn_data=([pack, boss], {}), hops=hops)
        self.assertTrue(any('seq 2 walk into pull' in e and 'living 101 1' in e for e in errs2), errs2)

    def test_scoped_check_keeps_the_stand_boss_departure(self):
        pack = dict(guid=1, entry=101, x=50.0, y=50.0, z=0.0, move=0, path=0)
        boss = dict(guid=2, entry=110, x=100.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): dict(row('boss', 100.0, 0.0, 8192), entry=110),
                 (0, 2): row('move', 0.0, 100.0), (0, 3): row('pull', 0.0, 100.0)}
        units = [unit(3, 0, 999, 0.0, 100.0)]
        for sc in (PC.scope_rows((0, 1, 1)), PC.scope_rows((0, 3, 3))):   # the boss row, or the pull it leads to
            errs, _ = PC.clearance(steps, units, 0, spawn_data=([pack, boss], {}), scope=sc)
            self.assertTrue(any('seq 2 walk' in e and 'living 101 1' in e for e in errs), (sc, errs))

    def test_plain_pull_after_a_stand_boss_checks_the_boss_side(self):
        pack = dict(guid=1, entry=101, x=50.0, y=50.0, z=0.0, move=0, path=0)
        boss = dict(guid=2, entry=110, x=100.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): dict(row('boss', 100.0, 0.0, 8192), entry=110),
                 (0, 2): row('pull', 0.0, 100.0)}
        errs, _ = PC.clearance(steps, [unit(2, 0, 999, 0.0, 100.0)], 0, spawn_data=([pack, boss], {}))
        self.assertTrue(any('seq 2 walk into pull' in e and 'living 101 1' in e for e in errs), errs)

    def test_stand_pull_fallback_walk_is_checked(self):
        # a pack 30 yd from the stand (past the 25 yd stand rule) on the stand-pull's fallback hop to its target
        pack = dict(guid=1, entry=101, x=0.0, y=30.0, z=0.0, move=0, path=0)
        target = dict(guid=2, entry=102, x=0.0, y=60.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): row('pull', 0.0, 60.0, 8192)}
        errs, _ = PC.clearance(steps, [unit(1, 0, 102, 0.0, 60.0)], 0, spawn_data=([pack, target], {}))
        self.assertTrue(any('seq 1 walk into pull' in e and 'living 101 1' in e for e in errs), errs)
        self.assertFalse(any('stand' in e for e in errs), errs)

    def test_stand_pull_fallback_follows_the_supplied_hops(self):
        # the runtime approaches an unseen stand target by a navmesh path from the lead bot at the stand
        # (TbRunFactsPure.h: an unseen row reads PathFromLead to the step point): a detour hop that passes a living pack counts
        pack = dict(guid=1, entry=101, x=40.0, y=30.0, z=0.0, move=0, path=0)
        target = dict(guid=2, entry=102, x=0.0, y=60.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 0.0, 0.0), (0, 1): row('pull', 0.0, 60.0, 8192)}
        units = [unit(1, 0, 102, 0.0, 60.0)]
        straight, _ = PC.clearance(steps, units, 0, spawn_data=([pack, target], {}))
        self.assertFalse(any('living 101 1' in e for e in straight), straight)   # the pack is 40 yd off the straight line
        hops = {(0, 1): [(40.0, 0.0, 0.0), (40.0, 60.0, 0.0)]}
        errs, _ = PC.clearance(steps, units, 0, spawn_data=([pack, target], {}), hops=hops)
        self.assertTrue(any('seq 1 walk into pull' in e and 'living 101 1' in e and '0.0 yd' in e for e in errs), errs)

    def test_boss_add_outside_the_row_radius_stays_alive(self):
        # the live boss step lists no creature beyond its radius (TbRunFactsPure.h:791): an `entries` add outside it is never in the
        # fight, so the row cannot claim it dead and the next walk over its spot must be flagged
        boss = dict(guid=1, entry=8580, x=0.0, y=0.0, z=0.0, move=0, path=0)
        add = dict(guid=2, entry=8581, x=12.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580, entries='8581', radius=5.0),
                 (0, 1): row('move', 12.0, 0.0)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([boss, add], {}))
        self.assertTrue(any('seq 1 walk' in e and 'living 8581 2' in e and '0.0 yd' in e for e in errs), errs)
        # a zero radius loads as the loader's 30 (DungeonPlanPolicy.h kPlanDefaultBossRadius): the add is in the fight, dead after it
        tight = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580, entries='8581', radius=0.0), (0, 1): row('move', 12.0, 0.0)}
        errs0, _ = PC.clearance(tight, [], 0, spawn_data=([boss, add], {}))
        self.assertFalse(any('seq 1 walk' in e and '8581' in e for e in errs0), errs0)

    def test_ambiguous_boss_spawn_keeps_the_candidates_live(self):
        # a later row owns the nearest spawn of the boss's entry: the boss row claims nothing and the other spawn stays a joiner
        near = dict(guid=9, entry=8580, x=2.0, y=0.0, z=0.0, move=0, path=0)
        far = dict(guid=10, entry=8580, x=9.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580), (0, 5): dict(row('pull', 2.0, 0.0), entries='8580')}
        units = [unit(5, 0, 8580, 2.0, 0.0)]
        errs, _ = PC.clearance(steps, units, 0, spawn_data=([near, far], {}))
        self.assertTrue(any('living 8580 10' in e and 'joins the fight' in e for e in errs), errs)

    def test_direct_move_is_not_a_stand(self):
        # the live stand (DungeonRunPolicy.h StandPullStand) must be a plain `move`: a direct hop before a flagged boss leaves the
        # boss running as a plain pull, so its walk is checked
        pack = dict(guid=1, entry=101, x=0.0, y=3.0, z=0.0, move=0, path=0)
        boss = dict(guid=2, entry=110, x=0.0, y=20.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 100.0, 100.0), (0, 1): row('move_direct', 0.0, 5.0),
                 (0, 2): dict(row('boss', 0.0, 20.0, 8192), entry=110)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([pack, boss], {}))
        self.assertFalse(any('stand' in e for e in errs), errs)
        self.assertTrue(any('seq 2 walk into boss' in e and 'living 101 1' in e for e in errs), errs)

    def test_overlay_rejects_replacing_step_rows(self):
        # REPLACE INTO would swap the rows the server loads; the overlay must not pass the old ones
        import test_plan_rows_forever as T
        text = "REPLACE INTO `ai_dungeon_step` (`plan`, `leg`, `seq`) VALUES ('p', 0, 0);"
        self.assertTrue(T._writes_plan_steps(text, 'p'))
        self.assertRaises(ValueError, T.apply_migration, {}, [], text, 'p')

    def test_overlay_rejects_resequencing_onto_a_taken_key(self):
        import test_plan_rows_forever as T
        row0 = dict(plan='p', leg=0, kind='move', entry=0, y=0.0, z=0.0, radius=0, item=0, param=0, flags=0, timeout_s=0,
                    entries='', comment='')
        rows = {(0, 1): dict(row0, seq=1, x=1.0), (0, 2): dict(row0, seq=2, x=2.0)}
        text = "UPDATE `ai_dungeon_step` SET `seq` = 2 WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;"
        self.assertRaises(ValueError, T.apply_migration, rows, [], text, 'p')
        # a leg move is rekeyed under the whole primary key, and a move onto a taken key raises
        moved, _ = T.apply_migration(rows, [], "UPDATE `ai_dungeon_step` SET `leg` = 1 WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;", 'p')
        self.assertEqual(moved[(1, 1)]['leg'], 1)
        self.assertNotIn((0, 1), moved)
        self.assertRaises(ValueError, T.apply_migration, moved, [],
                          "UPDATE `ai_dungeon_step` SET `leg` = 0, `seq` = 2 WHERE `plan` = 'p' AND `leg` = 1 AND `seq` = 1;", 'p')
        # an update that moves the row to another plan is a cross-plan transfer: the overlay cannot model it and refuses, for the
        # source and for the destination plan alike
        move_plan = "UPDATE `ai_dungeon_step` SET `plan` = 'q' WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;"
        self.assertTrue(T._writes_plan_steps(move_plan, 'q'))
        self.assertRaises(ValueError, T.apply_migration, rows, [], move_plan, 'p')
        self.assertRaises(ValueError, T.apply_migration, {}, [], move_plan, 'q')

    def test_overlay_fills_insert_columns_the_schema_defaults(self):
        import test_plan_rows_forever as T
        # the shipped schema defaults flags, entries, comment and the rest; the server loads such an INSERT, so the overlay must too
        text = ("INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `x`, `y`, `z`) VALUES\n"
                "('p', 0, 1, 'pull', 0.0, 60.0, 0.0);\n")
        rows, _ = T.apply_migration({}, [], text, 'p')
        got = rows[(0, 1)]
        self.assertEqual((got['flags'], got['entry'], got['radius'], got['timeout_s'], got['entries'], got['comment']),
                         (0, 0, 0, 0, '', ''))
        self.assertEqual(PC.clearance(rows, [], 0, spawn_data=([], {}))[0], [])   # clearance reads flags off this row
        utext = ("INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`) VALUES\n"
                 "('p', 0, 1, 0, 110, 0.0, 60.0, 0.0);\n")
        _, units = T.apply_migration(rows, [], utext, 'p')
        self.assertEqual((units[0]['role'], units[0]['comment']), ('pack', ''))
        with self.assertRaises(ValueError):   # a NOT NULL column without a default still has to be in the INSERT
            T.apply_migration({}, [], "INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `x`, `y`, `z`) "
                                      "VALUES ('p', 0, 1, 0, 0.0, 60.0, 0.0);", 'p')

    def test_overlay_rejects_an_insert_select_on_a_step_table(self):
        import test_plan_rows_forever as T
        text = ("INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`) "
                "SELECT `plan`, `leg`, `seq` FROM `ai_dungeon_step_copy`;")
        self.assertTrue(T._writes_plan_steps(text, 'p'))
        self.assertRaises(ValueError, T.apply_migration, {}, [], text, 'p')

    def test_overlay_reads_values_tuples_across_line_breaks(self):
        import test_plan_rows_forever as T
        cols = ('`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, '
                '`entries`, `comment`')
        text = (f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES\n"
                "('p', 0, 1, 'move', 0, 1.0, 0.0, 0.0, 0, 0, 0, 0, 0, '', '')\n"
                ", ('p', 0, 2, 'move', 0, 2.0, 0.0, 0.0, 0, 0, 0, 0, 0, '', '');")
        got, _ = T.apply_migration({}, [], text, 'p')
        self.assertEqual(sorted(got), [(0, 1), (0, 2)])   # the tuple after the leading comma is read, not dropped

    def test_final_plan_applies_route_updates_beside_a_plan_header(self):
        import tempfile
        import test_plan_rows_forever as T
        cols = ('`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, '
                '`entries`, `comment`')
        plan_cols = '`plan`, `map`, `cc_priority`, `cc_always`, `kill_first`, `source`, `comment`'
        with tempfile.TemporaryDirectory() as tmp:
            wdir = os.path.join(tmp, 'sql', 'world')
            os.makedirs(wdir)
            with open(os.path.join(wdir, '2026_11_20_00_tortoisebots_plan_temp_mix.sql'), 'w', encoding='utf-8') as f:
                f.write(f"INSERT INTO `ai_dungeon_plan` ({plan_cols}) VALUES\n('temp_mix', 389, '', '', '', 'test', '');\n"
                        f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES\n"
                        "('temp_mix', 0, 1, 'move', 0, 10.0, 0.0, 0.0, 0, 0, 0, 0, 0, '', '');\n")
            with open(os.path.join(wdir, '2026_12_01_00_tortoisebots_plan_other_mix.sql'), 'w', encoding='utf-8') as f:
                f.write(f"INSERT INTO `ai_dungeon_plan` ({plan_cols}) VALUES\n('other_mix', 389, '', '', '', 'test', '');\n"
                        "UPDATE `ai_dungeon_step` SET `x` = 99.0 WHERE `plan` = 'temp_mix' AND `leg` = 0 AND `seq` = 1;\n")
            saved = T.ROOT
            try:
                T.ROOT = tmp
                rows, _ = T.final_plan('temp_mix')
            finally:
                T.ROOT = saved
        self.assertEqual(rows[(0, 1)]['x'], 99.0)   # the route update beside another plan's header was applied

    def test_final_plan_replays_a_base_files_updates(self):
        import tempfile
        import test_plan_rows_forever as T
        cols = ('`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, '
                '`entries`, `comment`')
        plan_cols = '`plan`, `map`, `cc_priority`, `cc_always`, `kill_first`, `source`, `comment`'
        with tempfile.TemporaryDirectory() as tmp:
            wdir = os.path.join(tmp, 'sql', 'world')
            os.makedirs(wdir)
            with open(os.path.join(wdir, '2026_11_20_00_tortoisebots_plan_temp_base.sql'), 'w', encoding='utf-8') as f:
                f.write(f"INSERT INTO `ai_dungeon_plan` ({plan_cols}) VALUES\n('temp_base', 389, '', '', '', 'test', '');\n"
                        f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES\n"
                        "('temp_base', 0, 1, 'move', 0, 10.0, 0.0, 0.0, 0, 0, 0, 0, 0, '', '');\n"
                        "UPDATE `ai_dungeon_step` SET `x` = 99.0 WHERE `plan` = 'temp_base' AND `leg` = 0 AND `seq` = 1;\n")
            saved = T.ROOT
            try:
                T.ROOT = tmp
                rows, _ = T.final_plan('temp_base')
            finally:
                T.ROOT = saved
        self.assertEqual(rows[(0, 1)]['x'], 99.0)   # the base file's own UPDATE is replayed, not only its INSERTs

    def test_overlay_deletes_a_seq_range_with_between(self):
        import test_plan_rows_forever as T
        row0 = dict(plan='p', leg=0, kind='move', entry=0, x=0.0, y=0.0, z=0.0, radius=0, item=0, param=0,
                    flags=0, timeout_s=0, entries='', comment='')
        rows = {(0, s): dict(row0, seq=s) for s in (27, 28, 30, 42, 43)}
        units = [dict(plan='p', leg=0, seq=s, idx=0, entry=1, x=0.0, y=0.0, z=0.0, role='pack', comment='')
                 for s in (27, 28, 30, 42, 43)]
        text = ("DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'p' AND `leg` = 0 AND `seq` BETWEEN 28 AND 42;\n"
                "DELETE FROM `ai_dungeon_step` WHERE `plan` = 'p' AND `leg` = 0 AND `seq` BETWEEN 28 AND 42;\n")
        got, kept = T.apply_migration(rows, units, text, 'p')
        self.assertEqual(sorted(k[1] for k in got), [27, 43])   # both ends included, the rows outside the range stay
        self.assertEqual(sorted(u['seq'] for u in kept), [27, 43])
        # BETWEEN is two words the clause splitter also takes for a separator; a plan another name keeps its rows
        other = T.apply_migration(rows, units, text, 'q')
        self.assertEqual(len(other[0]), 5)
        self.assertEqual(len(other[1]), 5)

    def test_overlay_reverts_a_rolled_back_transaction(self):
        import test_plan_rows_forever as T
        row0 = dict(plan='p', leg=0, seq=1, kind='pull', entry=110, x=1.0, y=2.0, z=3.0, radius=20.0, item=0, param=0,
                    flags=0, timeout_s=0, entries='', comment='')
        rows = {(0, 1): dict(row0)}
        units = [dict(plan='p', leg=0, seq=1, idx=0, entry=110, x=1.0, y=2.0, z=3.0, role='pack', comment='')]
        text = ("START TRANSACTION;\n"
                "UPDATE `ai_dungeon_step` SET `flags` = 8192 WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;\n"
                "DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;\n"
                "ROLLBACK;\n")
        self.assertTrue(T._writes_plan_steps(text, 'p'))
        got, kept = T.apply_migration(rows, units, text, 'p')
        self.assertEqual(got[(0, 1)]['flags'], 0)   # the server keeps the pre-transaction rows
        self.assertEqual(len(kept), 1)
        committed, _ = T.apply_migration(rows, units, text.replace('ROLLBACK', 'COMMIT'), 'p')
        self.assertEqual(committed[(0, 1)]['flags'], 8192)   # committed writes are kept
        with self.assertRaises(ValueError):   # savepoints are not modelled: fail closed instead of keeping the writes
            T.apply_migration(rows, units, text.replace('ROLLBACK', 'ROLLBACK TO SAVEPOINT s'), 'p')

    def test_overlay_rejects_an_unterminated_transaction(self):
        import test_plan_rows_forever as T
        # a file that ends inside the transaction loads nothing on the server (the client discards it): keeping the writes
        # would validate rows the server never holds, so the overlay refuses like it does for a savepoint rollback
        row0 = dict(plan='p', leg=0, seq=1, kind='pull', entry=110, x=1.0, y=2.0, z=3.0, radius=20.0, item=0, param=0,
                    flags=0, timeout_s=0, entries='', comment='')
        rows = {(0, 1): dict(row0)}
        update = "UPDATE `ai_dungeon_step` SET `flags` = 8192 WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;\n"
        for text in ("START TRANSACTION;\n" + update, "BEGIN;\n" + update):
            with self.assertRaisesRegex(ValueError, 'unterminated transaction'):
                T.apply_migration(rows, [], text, 'p')
        with self.assertRaisesRegex(ValueError, 'unterminated transaction'):
            T.apply_migration({}, [], "BEGIN;\nINSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `x`, `y`, "
                                      "`z`) VALUES ('p', 0, 1, 'move', 1.0, 2.0, 0.0);\n", 'p')
        # a trailing COMMIT (or ROLLBACK) still ends the transaction normally
        got, _ = T.apply_migration(rows, [], "START TRANSACTION;\n" + update + "COMMIT;\n", 'p')
        self.assertEqual(got[(0, 1)]['flags'], 8192)

    def test_main_help_prints_usage_and_exits_zero(self):
        for flag in ('--help', '-h'):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(PC.main([flag]), 0)
            self.assertIn('usage: plan_clearance.py', out.getvalue())
        # the usage names the real options, so a help reader is not told about a flag main() does not read
        self.assertIn('--pins', PC.USAGE)
        self.assertIn('--scope', PC.USAGE)

    def test_overlay_resolves_column_names_case_insensitively(self):
        import test_plan_rows_forever as T
        # MySQL resolves a column name case-insensitively: `SET X` sets x, and the row must not grow an 'X' key clearance never reads
        row0 = dict(plan='p', leg=0, seq=1, kind='move', entry=0, x=1.0, y=0.0, z=0.0, radius=0, item=0, param=0,
                    flags=0, timeout_s=0, entries='', comment='')
        rows = {(0, 1): dict(row0)}
        got, _ = T.apply_migration(rows, [], "UPDATE `ai_dungeon_step` SET `X` = 25 WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;", 'p')
        self.assertEqual(got[(0, 1)]['x'], 25)
        self.assertNotIn('X', got[(0, 1)])
        with self.assertRaises(ValueError):   # a column the table does not have
            T.apply_migration(rows, [], "UPDATE `ai_dungeon_step` SET `nope` = 1 WHERE `plan` = 'p' AND `leg` = 0 AND `seq` = 1;", 'p')
        cols = '`PLAN`, `LEG`, `SEQ`, `KIND`, `X`, `Y`, `Z`'
        rows2, _ = T.apply_migration({}, [], f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES ('p', 0, 1, 'move', 2.0, 0.0, 0.0);", 'p')
        self.assertEqual((rows2[(0, 1)]['x'], rows2[(0, 1)]['flags']), (2.0, 0))
        dup = (f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES ('p', 0, 1, 'move', 3.0, 0.0, 0.0) "
               "ON DUPLICATE KEY UPDATE `X` = VALUES(`X`);")
        got2, _ = T.apply_migration(rows2, [], dup, 'p')
        self.assertEqual(got2[(0, 1)]['x'], 3.0)

    def test_overlay_applies_duplicate_key_updates(self):
        import test_plan_rows_forever as T
        cols = ('`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, '
                '`entries`, `comment`')
        vals = "('p', 0, 1, 'move', 0, 0.0, 5.0, 0.0, 0, 0, 0, 0, 0, '', '')"
        rows = {(0, 1): dict(plan='p', leg=0, seq=1, kind='move', entry=0, x=100.0, y=0.0, z=0.0, radius=0, item=0, param=0,
                             flags=0, timeout_s=0, entries='', comment='')}
        dup = f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES\n{vals}\nON DUPLICATE KEY UPDATE `x` = 200.0, `y` = VALUES(`x`);"
        got, _ = T.apply_migration(rows, [], dup, 'p')
        self.assertEqual((got[(0, 1)]['x'], got[(0, 1)]['y']), (200.0, 0.0))   # the server's row, not the VALUES tuple
        with self.assertRaises(ValueError):   # a plain INSERT of a key the table already holds does not load on the server
            T.apply_migration(rows, [], f"INSERT INTO `ai_dungeon_step` ({cols}) VALUES\n{vals};", 'p')
        ignored, _ = T.apply_migration(rows, [], f"INSERT IGNORE INTO `ai_dungeon_step` ({cols}) VALUES\n{vals};", 'p')
        self.assertEqual(ignored[(0, 1)]['x'], 100.0)

    def test_boss_joiner_measures_from_the_boss_spawn(self):
        # the boss stands 14 yd off his row's point and an enemy 14 yd beyond him: 14 yd from the boss, not 28 from the point
        boss = dict(guid=1, entry=8580, x=14.0, y=0.0, z=0.0, move=0, path=0)
        enemy = dict(guid=2, entry=8581, x=28.0, y=0.0, z=0.0, move=0, path=0)
        steps = {(0, 0): dict(row('boss', 0.0, 0.0), entry=8580)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([boss, enemy], {}))
        self.assertTrue(any('seq 0' in e and 'living 8581 2' in e and 'joins the fight' in e for e in errs), errs)

    def test_stand_boss_pull_checks_the_stand_and_holds_the_party_there(self):
        # kPlanFlagStandPull on a boss row (DungeonPlanPolicy.h): the move before it is the stand, and the party stays on it
        pack = dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0)
        boss = dict(guid=9, entry=110, x=0.0, y=60.0, z=0.0, move=0, path=0)
        steps = {(0, 0): row('move', 100.0, 100.0), (0, 1): row('move', 0.0, 20.0),
                 (0, 2): dict(row('boss', 0.0, 60.0, 8192), entry=110), (0, 3): row('move', 0.0, 10.0)}
        errs, _ = PC.clearance(steps, [], 0, spawn_data=([pack, boss], {}))
        self.assertTrue(any('seq 1 stand' in e and 'living 101 1' in e for e in errs), errs)
        # the walk after the boss starts on the stand (10 yd from the pack: a warning), never on the boss point (0 yd: an error)
        self.assertFalse(any('seq 3 walk' in e and 'living 101 1' in e for e in errs), errs)

    def test_cli_applies_later_migration(self):
        import subprocess
        import tempfile
        cli = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'plan_clearance.py')
        for pred in ("WHERE `plan` = 'temp_cli'", "WHERE plan = 'temp_cli'"):   # quoted and bare plan predicates both apply
            with self.subTest(pred=pred), tempfile.TemporaryDirectory() as tmp:
                wdir = os.path.join(tmp, 'sql', 'world')
                os.makedirs(wdir)
                with open(os.path.join(wdir, '2026_11_20_02_tortoisebots_plan_temp_cli.sql'), 'w', encoding='utf-8') as f:
                    f.write(
                        "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `cc_priority`, `cc_always`, `kill_first`, `source`, `comment`) VALUES\n"
                        "('temp_cli', 389, '', '', '', 'test', '');\n"
                        "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES\n"
                        "('temp_cli', 0, 0, 'move', 0, -100.0, 200.0, -21.292, 0, 0, 0, 0, 0, '', ''),\n"
                        "('temp_cli', 0, 1, 'move', 0, -100.0, 210.0, -21.292, 0, 0, 0, 0, 0, '', '');\n"
                    )
                with open(os.path.join(wdir, '2026_12_01_00_tortoisebots_plan_temp_cli_move.sql'), 'w', encoding='utf-8') as f:
                    f.write(
                        "UPDATE `ai_dungeon_step` SET `x` = -45.030, `y` = -27.765, `z` = -21.292 "
                        f"{pred} AND `leg` = 0 AND `seq` = 1 AND `kind` = 'move';\n"
                    )
                env = dict(os.environ, TORTOISEBOTS_ROOT=tmp)
                res = subprocess.run([sys.executable, cli, 'temp_cli'], capture_output=True, text=True, env=env)
                self.assertEqual(res.returncode, 1, pred + '\n' + res.stdout + res.stderr)
                self.assertIn('20038041', res.stdout, pred)

    def test_final_plan_all_shipped_and_zulfarrak(self):
        import test_plan_rows_forever as T
        for name in sorted(T.shipped()):
            rows, units = T.final_plan(name)
            self.assertTrue(rows, name)
        zf_rows, zf_units = T.final_plan('zulfarrak')
        old_rows, old_units = T.zf_final_plan()
        self.assertEqual(zf_rows, old_rows)
        self.assertEqual(zf_units, old_units)
        self.assertRaises(ValueError, T.apply_migration, {}, [], "TRUNCATE TABLE `ai_dungeon_step`;", 'zulfarrak')

    def test_patroller_own_lane_and_same_path_members(self):
        lane = {7: [(100.0, 10.0, 0.0), (140.0, 10.0, 0.0)]}
        pat_a = dict(guid=3, entry=103, x=100.0, y=10.0, z=0.0, move=2, path=7)
        pat_b = dict(guid=4, entry=103, x=120.0, y=10.0, z=0.0, move=2, path=7)
        # (5a) row 1 owns patroller A while patroller B is owned by later row 3: lane 7 is not row 1's own (B still walks it and can
        # join), so row 1 reports the lane, and the lane stays alive at row 2
        steps = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 10.0, 8192),
                 (0, 2): row('move', 110.0, 10.0), (0, 3): row('pull', 120.0, 10.0, 8192)}
        units = [unit(1, 0, 103, 100.0, 10.0), unit(3, 0, 103, 120.0, 10.0)]
        errs, _ = PC.clearance(steps, units, 0, spawn_data=([pat_a, pat_b], lane))
        self.assertTrue(any('seq 1' in e and 'lane 7' in e and 'joins the fight' in e for e in errs), errs)
        self.assertTrue(any('seq 2 walk' in e and 'lane 7' in e for e in errs), errs)
        # (5b) an unlisted pathed spawn B on lane 7 is not row 1's own (only a unit row owns a spawn): the lane is a living, unpulled
        # warning on the pull and on the next walk, never silently cleared
        steps_b = {(0, 0): row('move', 60.0, 0.0), (0, 1): row('pull', 100.0, 10.0, 8192), (0, 2): row('move', 110.0, 10.0)}
        errs_b, warns_b = PC.clearance(steps_b, [unit(1, 0, 103, 100.0, 10.0)], 0, spawn_data=([pat_a, pat_b], lane))
        self.assertTrue(any('seq 1' in w and 'UNPULLED lane 7' in w for w in warns_b), warns_b)
        self.assertTrue(any('seq 2 walk' in w and 'UNPULLED lane 7' in w for w in warns_b), warns_b)
        # (5c) static pack 10 yd from patrol pull stays a joiner; spawn at unit spot with another entry stays unowned
        static = dict(guid=5, entry=105, x=100.0, y=20.0, z=0.0, move=0, path=0)
        twin_other = dict(guid=6, entry=106, x=100.0, y=10.0, z=0.0, move=0, path=0)
        errs_c, _ = PC.clearance(steps_b, [unit(1, 0, 103, 100.0, 10.0)], 0, spawn_data=([pat_a, static, twin_other], lane))
        self.assertTrue(any('seq 1' in e and 'living 105 5' in e and 'joins' in e for e in errs_c), errs_c)
        self.assertTrue(any('seq 1' in e and 'living 106 6' in e and 'joins' in e for e in errs_c), errs_c)

    def test_deprecated_ahead_and_mate_yd(self):
        steps = {(0, 0): row('move', -40.0, 5.0), (0, 1): row('move', 40.0, 5.0)}
        base_errs = PC.clearance_errors(steps, [], 0, spawn_data=([self.PACK], {}))
        with warnings.catch_warnings(record=True) as caught:
            warnings.simplefilter('always')
            got = PC.clearance_errors(steps, [], 0, spawn_data=([self.PACK], {}), ahead=0, mate_yd=25.0)
        self.assertEqual(got, base_errs)
        dep = [w for w in caught if issubclass(w.category, DeprecationWarning)]
        self.assertEqual(len(dep), 1, caught)
        self.assertIn('ahead', str(dep[0].message))
        self.assertIn('mate_yd', str(dep[0].message))

    def test_clearance_findings_api(self):
        lane = {7: [(50.0, -30.0, 0.0), (50.0, 30.0, 0.0)]}
        spawns = [self.PACK, dict(guid=2, entry=102, x=100.0, y=0.0, z=0.0, move=0, path=0),
                  dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7),
                  dict(guid=4, entry=104, x=100.0, y=14.0, z=0.0, move=0, path=0)]
        steps = {(0, 0): row('move', -40.0, 5.0), (0, 1): row('move', 40.0, 5.0),
                 (0, 2): row('move', 60.0, 5.0), (0, 3): row('pull', 100.0, 0.0)}
        units = [unit(3, 0, 102, 100.0, 0.0)]
        findings = PC.clearance_findings(steps, units, 0, spawn_data=(spawns, lane))
        errs, warns = PC.clearance(steps, units, 0, spawn_data=(spawns, lane))
        self.assertEqual([f.text for f in findings if f.level == 'error'], errs)
        self.assertEqual([f.text for f in findings if f.level == 'warning'], warns)
        self.assertTrue(any(f.kind == 'pack' and f.ident == 1 and f.level == 'error' and f.leg == 0 and f.seq == 1 for f in findings), findings)
        self.assertTrue(any(f.kind == 'lane' and f.ident == 7 and f.level == 'warning' and f.leg == 0 and f.seq == 2 for f in findings), findings)
        self.assertTrue(any(f.kind == 'join' and f.ident == 4 and f.level == 'error' and f.leg == 0 and f.seq == 3 for f in findings), findings)


def _plan_rows(name):
    """(steps, units, map) of one committed plan migration, by file name (pinned: later rounds change the shipped rows)."""
    import test_plan_rows_forever as T
    warnings.simplefilter('ignore', ResourceWarning)
    path = os.path.join(T.ROOT, 'sql', 'world', name)
    table = T.read_plan(path)
    steps = {(int(s['leg']), int(s['seq'])): s for s in table['ai_dungeon_step'][1]}
    return steps, table.get('ai_dungeon_step_unit', (None, []))[1], int(table['ai_dungeon_plan'][1][0]['map'])


class RealCatches(unittest.TestCase):
    """The real findings the defaults must keep (committed plan rows and spawn data)."""

    def test_stratholme_live_round_1_approach(self):
        steps, units, mp = _plan_rows('2026_12_03_91_tortoisebots_plan_stratholme_live.sql')
        errs, warns = PC.clearance(steps, units, mp, scope=lambda q: q == (0, 24) or q == (0, 25) or q == (0, 26))
        pack = sorted(float(e.split(': ')[1].split(' ')[0]) for e in errs if 'lane' not in e)
        lane = sorted(float(e.split(': ')[1].split(' ')[0]) for e in errs + warns if 'lane' in e)   # unpulled lanes are warnings
        self.assertTrue(any(3.0 <= d <= 4.0 for d in pack) and any(6.5 <= d <= 7.7 for d in pack), pack)   # road packs 3.7-7.7 yd
        self.assertTrue(any(6.0 <= d <= 7.0 for d in lane) and any(8.0 <= d <= 8.6 for d in lane), lane)   # lanes 6.4-8.5 yd

    def test_dire_maul_north_loop_lane(self):
        steps, units, mp = _plan_rows('2026_11_23_14_tortoisebots_plan_dire_maul_north.sql')
        errs, warns = PC.clearance(steps, units, mp)
        near = [e for e in errs + warns if 'lane 801972290' in e and float(__import__('re').search(r'(\d+\.\d) yd', e).group(1)) < 3.0]
        self.assertTrue(near, 'the patrol loop 801972290 (a rest 2.7 yd from it was a real HIGH) is no longer found')


if __name__ == '__main__':
    unittest.main()
