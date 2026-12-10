#!/usr/bin/env python3
"""Plan clearance check (TBF #1004, round 4): for any dungeon plan, in plan order, every walk, rest, stand and pull against every pack
and every patrol lane that is still alive at that row. Real danger is an ERROR; softer cases are WARNINGS, never silence.

    errors, warnings = clearance(steps, units, 329)   # steps {(leg, seq): row}, units [row]: the whole plan, every leg, in order
    findings = clearance_findings(steps, units, 329)  # Finding(leg, seq, what, kind, ident, yd, level, text)
    print_warnings(warnings)                          # clearance_errors(...) returns the errors only

Call it for any plan: `steps` {(leg, seq): row dict with kind, x, y, z, flags}, `units` [dict with leg, seq, idx, entry, x, y, z], the
map id; an empty error list passes. Callers that inspect findings (e.g. stale-pin checks) use `clearance_findings` or
`load_pins` + `used_pins` / `unused_pins`, never a regex on the formatted text. `scope=lambda q: q[0] == 0` limits the rows checked
(liveness still follows the whole plan);
`hops` {(leg, seq): [(x, y, z)]} gives the navmesh walks (else the straight line); `spawn_data` (spawns, paths) replaces the map's
committed lists (tests). Distances are exact (point-to-segment, segment-to-segment), 2D, on one storey (z within `dz`, 8).

Liveness (plan order, legs ascending, seq ascending):
  * a spawn dies at the first pull row whose unit rows stand on it (same entry, within 0.6 yd). A mover (a patroller or wanderer)
    is matched where the capture saw it: a unit row of its entry within `roam_yd` (15) of its spawn or patrol lane pulls it. Only a
    unit row makes a spawn a row's own (the live runner tells escorts by creature formation, which these lists do not carry): another
    spawn on the same waypoint path stays alive, since two independent patrols can share a path.
    A patrol lane stays alive until the row that pulls its last patroller. A unit that is not listed is NOT folded into a pack:
    it stays alive until its own row (the joiner rule below finds it). A boss row without a unit row for a target entry owns the
    nearest spawn of that entry within 15 yd of the row's point (the boss, or an add it kills first), so the boss is never his own
    joiner and is dead after the row; extra spawns of the same entry stay living joiners, and when another row already owns that
    nearest spawn the boss row claims nothing (an ambiguous target keeps every candidate alive). An `entries` add is claimed only
    inside the row's radius too (a zero radius loads as 30, DungeonPlanPolicy.h): the live boss step lists no creature beyond it
    (TbRunFactsPure.h), so the add is never in the fight and stays a living joiner;
  * UNOWNED units are ALWAYS alive: a spawn no row owns is alive for the whole plan. A lane no row pulls (a patroller no row owns,
    or a lane with no spawn row) is only ever a WARNING (`UNPULLED lane`, never hidden: dire_maul_north's corridor Brute was such a
    patrol and wiped a run); `unpulled_lanes=True` makes them errors. Pool alternates (guid >= 25000000) are left out; `neutral`
    entries are in no pull and ignored; a wanderer's `wander` (yd, optional 9th column of the spawns lists; the committed lists do not
    carry it yet: 0) is taken off the distance.

Rules, per row inside `scope`:
  * walk (`move`, `move_direct`, `move_hop_exact`), `walk into pull` and `walk into boss`: the hop from the party's last spot (the
    previous move, boss row or plain pull; a stand pull does not move the party) to the row. Closer than `walk_error_yd` (10) to a
    living pack unit or lane is an ERROR, closer than `walk_yd` (15) a WARNING (`walk_lane_*`, `pull_walk_*` set other distances).
    Only the LAST move into a plain pull or boss (rest rows may sit between) may pass that pull's own units and lanes; the earlier
    moves of the chain are checked normally (a chain of 12 moves passing 3 yd from a pack pulled on the 13th row is an error), and
    a STAND pull has no exemption: no move may pass within 10 yd of its own units (the stand exists to keep the party away). The first
    point of a `hops` walk is the party's last spot and the last the row; a `move_direct` / `move_hop_exact` walks the straight line
    itself (supplied hops are not its route), so `hops` is ignored there;
  * stand: a stand pull (flag 8192, on a `pull` or a `boss` row) takes its stand only from the row IMMEDIATELY before it, and that
    row must be a plain `move` of the same leg (runtime/DungeonRunPolicy.h StandPullStand): a rest, a `move_direct`, a
    `move_hop_exact` or any other row between means no stand, and the flagged row runs as a plain pull. The stand point must stay
    `stand_yd` (25, an error) from every living unit and lane except the pull's own, and the party stays there for the row's fight.
    A stand row is not always held there: when its target stays unseen after the stand wait the run walks from the stand to its
    point (a stand BOSS at once, a stand pull past its cap) by a navmesh path, so that route is checked (the row's supplied hops,
    else the straight line), and the row after it is checked from the stand and from the row's point, each by its own supplied
    hops (else the straight line);
  * rest: like a walk, `rest_error_yd` / `rest_yd`;
  * joiner (every pull and boss row; a boss row without unit rows owns its own boss spawn, see liveness): a living unit the row
    does not own within `join_error_yd` (16.5, 3D) of the row's own positions is an ERROR on that row (it joins the fight), within
    `join_warn_yd` (25) a WARNING. A living patrol lane counts the same (waive kind `join`, id the path id); a lane is exempt on the
    row while every member still living at that row belongs to it (a patroller the plan pulls later still walks it and can join),
    and it stays alive for later rows until its last patroller is pulled; an unpulled lane is a warning only;
  * heights: a sloped walk is clipped to the part within `dz` (8) of the unit or lane (not judged at its closest XY point alone),
    and a unit row owns a spawn only on its own floor (3D). The 8 yd band misses a cross-floor pack 18-21 yd away in 3D (the
    Gnomeregan round-2 work found it): widening the band is a separate follow-up, deliberately not changed here;
`waive` maps (leg, seq, 'pack', 'lane' or 'join', spawn guid or path id) to (floor_yd, reason) (`load_pins` reads it from a per-plan pins file): the finding is accepted while the distance
stays at `floor_yd` or more (a waiver is a recorded exception with a floor, never a blank cheque).

HOW A PLAN PR USES IT. The helper reports RISK, not proven wipes: on the plans proven clean live it still reports hundreds of
errors (Deadmines 309), so it is NOT a whole-plan gate. A plan PR runs it on the legs and rows it CHANGES
(`scope=scope_rows(2, (3, 10, 40))`; a walk is checked when either of its end rows or the pull/boss row it leads into is in scope,
and a stand is checked when its move or stand pull is in scope, so editing a pull row's units re-checks the approach/stand before
it; the command line overlays later migrations via `test_plan_rows_forever.final_plan` and exits 1 on an unwaived error, 0 on
warnings only, 0 after printing its usage on `--help`); every error there is fixed or pinned in the plan's pins file
(`load_pins`, a floor and a reason each; `unused_pins` lists pins no finding needs); warnings are printed (`print_warnings`)
and read, not enforced; untouched legs and untouched plans are not required to pass.

Tests: test_plan_clearance.py holds synthetic rules and two real catches on the committed rows (stratholme_live round 1: road packs
3.7-7.1 yd and lanes 6.4-8.5 yd off the approach; the dire_maul_north patrol loop 801972290).
"""
import collections
import math
import os
import re
import sys
import warnings

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import plan_rows_forever as P  # noqa: E402

STAND_PULL_FLAG = 8192
POOL_GUID = 25000000
OWN_TOL_YD = 0.6
MOVE_KINDS = ('move', 'move_direct', 'move_hop_exact')
# `move_direct` (a straight walk over a navmesh gap) and `move_hop_exact` (the same, launched from the exact point before it) walk
# the straight line the bots take: supplied navmesh hops are not their route.
DIRECT_KINDS = ('move_direct', 'move_hop_exact')
# A boss row with no unit row for the boss still owns the spawn it kills: the nearest spawn of its entry (or of one of its `entries`)
# within the plan check's spawn match distance (kPlanUnitSpawnYd, TbPlanMatch.h kNearYd).
BOSS_OWN_YD = 15.0
# A plan's zero boss radius loads as this (DungeonPlanPolicy.h kPlanDefaultBossRadius): the live boss step lists only creatures
# within its radius (TbRunFactsPure.h:791), so an `entries` add outside it is not in the fight and stays alive.
BOSS_DEFAULT_RADIUS_YD = 30.0

Finding = collections.namedtuple('Finding', 'leg seq what kind ident yd level text')


def _seg_point(p, a, b):
    """(2D distance, z on the segment at the closest point) from point p to segment a-b: exact, not sampled."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    ln = dx * dx + dy * dy
    t = 0.0 if ln == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / ln))
    return math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy), a[2] + (b[2] - a[2]) * t


def _t_range(za, zb, z, dz):
    """The part [lo, hi] of t in [0, 1] where the segment's z (za -> zb) is within `dz` of `z` (None when it never is)."""
    if za == zb:
        return (0.0, 1.0) if abs(za - z) <= dz else None
    t0, t1 = sorted(((z - dz - za) / (zb - za), (z + dz - za) / (zb - za)))
    lo, hi = max(0.0, t0), min(1.0, t1)
    return (lo, hi) if lo <= hi else None


def _seg_point_z(p, a, b, dz):
    """Smallest 2D distance from point p to the part of segment a-b that is within `dz` in height of p (1e9 when none): the sloped
    walk is clipped to its height-feasible part, not judged at its closest XY point alone."""
    rng = _t_range(a[2], b[2], p[2], dz)
    if rng is None:
        return 1e9
    dx, dy = b[0] - a[0], b[1] - a[1]
    ln = dx * dx + dy * dy
    t = 0.0 if ln == 0 else ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / ln
    t = max(rng[0], min(rng[1], t))
    return math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy)


def _cross(o, a, b):
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])


def _seg_seg(a, b, c, d, dz, cutoff=1e9):
    """Smallest 2D distance between segments a-b and c-d at a point pair whose heights differ by at most `dz` (1e9 when none, or when
    it is `cutoff` or more). The 2D closest pair is used when it is height-feasible, else the height-feasible minimum is searched."""
    cands = []
    for p, q0, q1 in ((a, c, d), (b, c, d), (c, a, b), (d, a, b)):
        dist, z = _seg_point(p, q0, q1)
        cands.append((dist, p[2], z))
    d1, d2, d3, d4 = _cross(c, d, a), _cross(c, d, b), _cross(a, b, c), _cross(a, b, d)
    if d1 * d2 < 0 and d3 * d4 < 0:   # the segments cross
        t = d3 / (d3 - d4)
        u = d1 / (d1 - d2)
        cands.append((0.0, a[2] + (b[2] - a[2]) * u, c[2] + (d[2] - c[2]) * t))
    best2d = min(x[0] for x in cands)
    if best2d >= cutoff:
        return 1e9
    if any(x[0] <= best2d + 1e-9 and abs(x[1] - x[2]) <= dz for x in cands):
        return best2d

    def g(t):   # the closest feasible point of c-d to the point at t on a-b: (distance, feasible)
        p = (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t)
        rng = _t_range(c[2], d[2], p[2], dz)
        if rng is None:
            return 1e9
        dx, dy = d[0] - c[0], d[1] - c[1]
        ln = dx * dx + dy * dy
        u = 0.0 if ln == 0 else ((p[0] - c[0]) * dx + (p[1] - c[1]) * dy) / ln
        u = max(rng[0], min(rng[1], u))
        return math.hypot(p[0] - c[0] - u * dx, p[1] - c[1] - u * dy)
    n = 64
    vals = [g(i / n) for i in range(n + 1)]
    i = min(range(n + 1), key=vals.__getitem__)
    if vals[i] >= 1e9:
        return 1e9
    lo, hi = max(0.0, (i - 1) / n), min(1.0, (i + 1) / n)
    for _ in range(40):   # the minimum over the feasible t is convex: ternary search around the best grid point
        m1, m2 = lo + (hi - lo) / 3, hi - (hi - lo) / 3
        if g(m1) <= g(m2):
            hi = m2
        else:
            lo = m1
    best = min(vals[i], g((lo + hi) / 2))
    return best if best < cutoff else 1e9


def _segments(poly, closed=False):
    pts = list(poly) + ([poly[0]] if closed and len(poly) > 1 else [])
    return [(pts[i], pts[i + 1]) for i in range(len(pts) - 1)] or ([(pts[0], pts[0])] if pts else [])


def owners_of(units, spawns, paths=None, roam_yd=0.0):
    """({guid: (leg, seq)} of the first pull row that pulls each spawn, {(leg, seq): [guid]}).

    A spawn is pulled by a row when one of that row's unit rows stands on it (same entry, within 0.6 yd). A mover (movetype != 0) is
    matched where it was seen: with `roam_yd` > 0 a unit row of its entry within `roam_yd` of its spawn (a wanderer) or of its patrol
    lane (a patroller) pulls it, the nearest not yet pulled mover first. Only a unit row makes a spawn a row's own: the live runner
    tells escorts by creature formation, which these lists do not carry, so another spawn on the same waypoint path stays alive (two
    independent patrols can share a path). A spawn no row owns has no owner: it is alive for the whole plan."""
    paths = paths or {}
    by_entry = collections.defaultdict(list)
    for s in spawns:
        by_entry[s['entry']].append(s)
    lane_cache = {pid: _segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    owner, per_row = {}, collections.defaultdict(list)
    for u in sorted(units, key=lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))):
        ux, uy = float(u['x']), float(u['y'])
        best = None
        uz = float(u['z'])
        for s in by_entry.get(int(u['entry']), ()):
            d = math.dist((s['x'], s['y'], s['z']), (ux, uy, uz))   # exact ownership is 3D: stacked floors are different spawns
            if math.hypot(s['x'] - ux, s['y'] - uy) <= OWN_TOL_YD and abs(s['z'] - uz) <= 8.0 and (best is None or d < best[0]):
                best = (d, s['guid'])
        if best is None and roam_yd > 0:
            for s in by_entry.get(int(u['entry']), ()):
                if not s['move']:
                    continue
                if s['path'] in lane_cache:
                    d = min(_seg_point_z((ux, uy, uz), a, b, 8.0) for a, b in lane_cache[s['path']])
                elif abs(s['z'] - uz) <= 8.0:
                    d = math.hypot(s['x'] - ux, s['y'] - uy)
                else:
                    continue
                if d <= roam_yd:
                    rank = (s['guid'] in owner, d)
                    if best is None or rank < best[0]:
                        best = (rank, s['guid'])
        if best is None:
            continue
        key = (int(u['leg']), int(u['seq']))
        if best[1] not in per_row[key]:
            per_row[key].append(best[1])
        owner.setdefault(best[1], key)
    return owner, per_row


def clearance_findings(steps, units, map_id, walk_yd=15.0, walk_error_yd=10.0, stand_yd=25.0, hops=None, waive=None, neutral=(), scope=None,
                       dz=8.0, spawn_data=None, walk_lane_yd=None, walk_lane_error_yd=None, stand_lane_yd=None, roam_yd=15.0,
                       unpulled_lanes=False, rest_yd=None, rest_error_yd=None, pull_walk_yd=None, pull_walk_error_yd=None,
                       join_error_yd=16.5, join_warn_yd=25.0, used_pins=None, ahead=None, mate_yd=None):
    """List of `Finding(leg, seq, what, kind, ident, yd, level, text)` (`kind` is 'pack', 'lane' or 'join'; `ident` is spawn guid
    or path id; `level` is 'error' or 'warning'). Accepts and ignores deprecated `ahead` / `mate_yd` with one DeprecationWarning."""
    removed = [k for k, v in (('ahead', ahead), ('mate_yd', mate_yd)) if v is not None]
    if removed:
        warnings.warn(f"plan_clearance: {', '.join(removed)} removed and ignored", DeprecationWarning, stacklevel=2)
    walk_lane_yd = walk_yd if walk_lane_yd is None else walk_lane_yd
    walk_lane_error_yd = walk_error_yd if walk_lane_error_yd is None else walk_lane_error_yd
    stand_lane_yd = stand_yd if stand_lane_yd is None else stand_lane_yd
    rest_yd = walk_yd if rest_yd is None else rest_yd
    rest_error_yd = walk_error_yd if rest_error_yd is None else rest_error_yd
    pull_walk_yd = walk_yd if pull_walk_yd is None else pull_walk_yd
    pull_walk_error_yd = walk_error_yd if pull_walk_error_yd is None else pull_walk_error_yd
    spawns, paths = spawn_data or P.read_spawns(map_id)
    neutral = set(neutral)
    spawns = [s for s in spawns if s['guid'] < POOL_GUID and s['entry'] not in neutral]
    waive = waive or {}
    hops = hops or {}
    owner, per_row = owners_of(units, spawns, paths, roam_yd)
    by_guid = {s['guid']: s for s in spawns}
    packs = [s for s in spawns if not s['path'] or s['path'] not in paths]
    lane_segs = {pid: _segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    lane_members = collections.defaultdict(list)
    for s in spawns:
        if s['path'] in lane_segs:
            lane_members[s['path']].append(s)
    # a lane dies with its last patroller; a patroller no row owns keeps it for the whole plan, and so does a lane no spawn row uses
    lane_end = {}
    for s in spawns:
        pid = s['path']
        if not pid or pid not in paths:
            continue
        o = owner.get(s['guid'])
        if pid not in lane_end:
            lane_end[pid] = o
        elif lane_end[pid] is not None:
            lane_end[pid] = None if o is None else max(lane_end[pid], o)
    unit_pts = collections.defaultdict(list)
    for u in units:
        unit_pts[(int(u['leg']), int(u['seq']))].append((float(u['x']), float(u['y']), float(u['z'])))
    # A boss row that no unit row names for a target entry still owns the nearest spawn of it: the boss it kills, or an add it
    # kills first (`entries`). A unit row names the spawn, so nothing more is claimed for that entry: another spawn of the same
    # entry stays a living joiner (TBF #1098).
    for q in sorted(steps):
        r = steps[q]
        entry = int(r.get('entry') or 0)
        if r['kind'] != 'boss' or not entry:
            continue
        matched = {int(u['entry']) for u in units if (int(u['leg']), int(u['seq'])) == q}
        here = (float(r['x']), float(r['y']), float(r['z']))
        radius = float(r.get('radius') or 0.0) or BOSS_DEFAULT_RADIUS_YD   # the loader's zero-radius default (DungeonPlanPolicy.h:808)
        for want in dict.fromkeys([entry] + [int(e) for e in re.findall(r'\d+', str(r.get('entries') or ''))]):
            if want in matched:
                continue
            nearest = sorted((math.dist((s['x'], s['y'], s['z']), here), s['guid']) for s in packs if s['entry'] == want)
            # the nearest spawn is the one the row targets; when another row already owns it the plan is ambiguous, so nothing is
            # claimed here and every candidate stays a living joiner. The live boss step lists no creature beyond its radius
            # (TbRunFactsPure.h:791), so an `entries` add outside it is never in the fight and stays a living joiner.
            limit = BOSS_OWN_YD if want == entry else min(BOSS_OWN_YD, radius)
            if nearest and nearest[0][0] <= limit and nearest[0][1] not in owner:
                owner[nearest[0][1]] = q
                per_row[q].append(nearest[0][1])
    findings = []

    def alive(o, q):
        # a spawn pulled by row `o` is alive for every row before it (its own row holds it as the pull's own unit); no owner: always alive
        return o is None or o > q

    def report(q, what, kind, best, err_limit, warn_limit, ident, floor, force_warning=False, key=None):
        if used_pins is not None and key in waive and best < warn_limit:
            used_pins.add(key)
        if best < err_limit and (floor is None or best < floor):
            level, want = ('warning' if force_warning else 'error'), err_limit
        elif best < warn_limit and (floor is None or best < floor):
            level, want = 'warning', warn_limit
        else:
            return
        text = (f"leg {q[0]} seq {q[1]} {what}: {best:.1f} yd from the {'UNPULLED ' if force_warning else 'living '}{kind}{ident} "
                f"(want {want:.0f} or more)")
        findings.append(Finding(q[0], q[1], what, key[2], key[3], best, level, text))

    def check(q, poly, limits, skip_guids, skip_lanes, what):
        """limits: (pack error, pack warn, lane error, lane warn)."""
        pe, pw, le, lw = limits
        segs = _segments(poly)
        far = max(pw, lw) + max((s.get('wander', 0.0) for s in packs), default=0.0)
        lo = [min(p[i] for p in poly) - far for i in (0, 1)]
        hi = [max(p[i] for p in poly) + far for i in (0, 1)]
        for s in packs:
            if s['guid'] in skip_guids or not alive(owner.get(s['guid']), q):
                continue
            if not (lo[0] <= s['x'] <= hi[0] and lo[1] <= s['y'] <= hi[1]):
                continue
            best = 1e9
            for a, b in segs:
                best = min(best, _seg_point_z((s['x'], s['y'], s['z']), a, b, dz))
            best = max(0.0, best - s.get('wander', 0.0))   # a wanderer roams `wander` yd off its spawn
            report(q, what, '', best, pe, pw, f"{s['entry']} {s['guid']}", waive.get((q[0], q[1], 'pack', s['guid']), (None,))[0],
                   key=(q[0], q[1], 'pack', s['guid']))
        for pid, lsegs in lane_segs.items():
            if pid in skip_lanes or not alive(lane_end.get(pid), q):
                continue
            llo = [min(min(a[i], b[i]) for a, b in lsegs) for i in (0, 1)]
            lhi = [max(max(a[i], b[i]) for a, b in lsegs) for i in (0, 1)]
            if llo[0] > hi[0] or lhi[0] < lo[0] or llo[1] > hi[1] or lhi[1] < lo[1]:
                continue
            best = 1e9
            for a, b in segs:
                for c, d in lsegs:
                    v = _seg_seg(a, b, c, d, dz, lw)
                    if v < best:
                        best = v
            unpulled = lane_end.get(pid) is None and not unpulled_lanes
            report(q, what, 'lane ', best, le, lw, str(pid), waive.get((q[0], q[1], 'lane', pid), (None,))[0], force_warning=unpulled,
                   key=(q[0], q[1], 'lane', pid))

    def walk_poly(q, pos, here):
        if steps[q]['kind'] in DIRECT_KINDS:
            return [pos, here]   # a direct step walks the straight line, whatever hops a navmesh walk would take over the gap
        hop = [tuple(map(float, p)) for p in hops.get(q) or ()]
        if not hop:
            return [pos, here]
        # the navmesh walk starts where the party stands and ends on the row, whatever the hop's end points say
        return ([pos] if math.dist(pos, hop[0]) > 0.5 else []) + hop + ([here] if math.dist(hop[-1], here) > 0.5 else [])

    def own_of(key):
        own = tuple(per_row.get(key, ()))
        lanes = {by_guid[g]['path'] for g in own if g in by_guid and by_guid[g]['path']}
        # a lane is the row's own only while every member still living at the row belongs to it: another patroller the plan pulls
        # later still walks the lane and can join this fight (TBF #1098)
        return own, tuple(pid for pid in lanes
                          if all((o := owner.get(s['guid'])) is not None and o <= key for s in lane_members.get(pid, ())))

    order = sorted(steps)
    at = {q: i for i, q in enumerate(order)}

    def stand_of(i):
        """The stand the live runner takes for row `order[i]` (runtime/DungeonRunPolicy.h StandPullStand): the row immediately before
        it, when that row is a plain `move` of the same leg and this row is a pull or boss with the stand flag. None otherwise: a
        rest, a direct or exact hop or any other row between leaves the flagged row running as a plain pull."""
        q = order[i]
        r = steps[q]
        if i == 0 or r['kind'] not in ('pull', 'boss') or not int(r['flags']) & STAND_PULL_FLAG:
            return None
        prev = order[i - 1]
        return prev if prev[0] == q[0] and steps[prev]['kind'] == 'move' else None

    def next_non_rest(i):
        q = order[i]
        j = i + 1
        while j < len(order) and order[j][0] == q[0] and steps[order[j]]['kind'] == 'rest':
            j += 1
        return order[j] if j < len(order) and order[j][0] == q[0] else None

    def stand_pull(i):
        nxt = next_non_rest(i)
        return nxt if nxt is not None and stand_of(at[nxt]) == order[i] else None

    def approach_pull(i):
        """The plain pull or boss row that the move `order[i]` leads straight into: only the LAST move into a plain pull or boss
        (rest rows may sit between) is exempt from that pull's own units and lanes; earlier moves of the chain are checked normally.
        A stand pull has no exemption at all: the stand exists to keep the party away from its units. None otherwise."""
        nxt = next_non_rest(i)
        if (nxt is not None and steps[nxt]['kind'] in ('pull', 'boss')
                and stand_of(at[nxt]) != order[i]):
            return nxt
        return None

    pos, pos_row, alt_pos, alt_row = None, None, None, None   # alt_pos/alt_row: a stand row may be approached, so the next walk starts from its point too
    in_scope = lambda k: scope is None or scope(k)
    for i, q in enumerate(order):
        r = steps[q]
        here = (float(r['x']), float(r['y']), float(r['z']))
        kind = r['kind']
        inscope = scope is None or scope(q)
        if kind in MOVE_KINDS:
            n_pull = approach_pull(i)
            s_pull = stand_pull(i)
            lead_pull = n_pull or s_pull
            own, own_lanes = own_of(n_pull) if n_pull else ((), ())
            pull_in_scope = lead_pull is not None and in_scope(lead_pull)
            if pos is not None and math.dist(pos, here) > 0.5 and (inscope or in_scope(pos_row) or pull_in_scope):   # a walk belongs to both its end rows and the pull it leads into
                check(q, walk_poly(q, pos, here), (walk_error_yd, walk_yd, walk_lane_error_yd, walk_lane_yd), own, own_lanes, 'walk')
            if (alt_pos is not None and math.dist(alt_pos, here) > 0.5
                    and (inscope or in_scope(pos_row) or in_scope(alt_row) or pull_in_scope)):
                # the run approached the stand row's point: the party may walk on from that spot instead of the stand, by the
                # same navmesh walk (the row's supplied hops, else the straight line)
                check(q, walk_poly(q, alt_pos, here), (walk_error_yd, walk_yd, walk_lane_error_yd, walk_lane_yd), own, own_lanes, 'walk')
            if s_pull is not None and (inscope or in_scope(s_pull)):
                own, own_lanes = own_of(s_pull)
                check(q, [here], (stand_yd, stand_yd, stand_lane_yd, stand_lane_yd), own, own_lanes, 'stand')
            pos, pos_row, alt_pos, alt_row = here, q, None, None
        elif kind == 'rest':
            if inscope and stand_pull(i) is None:   # a rest before a stand pull is the stand, checked on its move row
                check(q, [here], (rest_error_yd, rest_yd, rest_error_yd, rest_yd), (), (), 'rest')
        elif kind in ('pull', 'boss'):
            own, own_lanes = own_of(q)
            is_stand = stand_of(i) is not None   # a stand pull is a pull OR a boss row, with a plain move right before it
            if not is_stand and pos is not None and math.dist(pos, here) > 0.5 and (inscope or in_scope(pos_row)):
                # the walk INTO a plain pull or boss (the party walks onto its own pack)
                check(q, walk_poly(q, pos, here), (pull_walk_error_yd, pull_walk_yd, walk_lane_error_yd, walk_lane_yd), own, own_lanes,
                      'walk into boss' if kind == 'boss' else 'walk into pull')
            if (not is_stand and alt_pos is not None and math.dist(alt_pos, here) > 0.5
                    and (inscope or in_scope(pos_row) or in_scope(alt_row))):
                # an approached stand row leaves the party on its point: the approach may start there instead of the stand,
                # by the same navmesh walk (the row's supplied hops, else the straight line)
                check(q, walk_poly(q, alt_pos, here), (pull_walk_error_yd, pull_walk_yd, walk_lane_error_yd, walk_lane_yd), own, own_lanes,
                      'walk into boss' if kind == 'boss' else 'walk into pull')
            if is_stand:
                # a stand row is not always held there: when its target stays unseen after the stand wait the run walks from the
                # stand to the point (runtime/DungeonRunPolicy.h: the unseen stand wait is a pull-row rule, and a pull past its cap
                # approaches too; the host reads a navmesh path from the lead bot to the step point, TbRunFactsPure.h:2289), so
                # that route is checked (the row's supplied hops, else the straight line) and the party may walk on from the point
                alt_pos, alt_row = here, q
                if pos is not None and math.dist(pos, here) > 0.5 and (inscope or in_scope(pos_row)):
                    check(q, walk_poly(q, pos, here), (pull_walk_error_yd, pull_walk_yd, walk_lane_error_yd, walk_lane_yd), own, own_lanes,
                          'walk into boss' if kind == 'boss' else 'walk into pull')
            if inscope:
                # the joiner rule: a living unit this row does not own, close to the fight's own positions, joins it. The own positions
                # are the unit rows and the spawns the row owns (a boss spawn can stand off the row's point); a boss row with neither
                # falls back to its point.
                base = list(unit_pts.get(q, ()))
                if kind == 'boss':
                    base += [(float(by_guid[g]['x']), float(by_guid[g]['y']), float(by_guid[g]['z'])) for g in own if g in by_guid]
                    base = base or [here]
                for s in packs:
                    if s['guid'] in own or not alive(owner.get(s['guid']), q) or s['entry'] in neutral:
                        continue
                    d = min((math.dist((s['x'], s['y'], s['z']), p) for p in base), default=1e9)
                    d = max(0.0, d - s.get('wander', 0.0))
                    jkey = (q[0], q[1], 'join', s['guid'])
                    fl = waive.get(jkey, (None,))[0]
                    if used_pins is not None and jkey in waive and d < join_warn_yd:
                        used_pins.add(jkey)
                    if d < join_error_yd and (fl is None or d < fl):
                        text = (f"leg {q[0]} seq {q[1]} {kind}: the living {s['entry']} {s['guid']} is {d:.1f} yd from the pull's own units "
                                f"and joins the fight (want {join_error_yd:g} or more)")
                        findings.append(Finding(q[0], q[1], kind, 'join', s['guid'], d, 'error', text))
                    elif d < join_warn_yd and (fl is None or d < fl):
                        text = (f"leg {q[0]} seq {q[1]} {kind}: the living {s['entry']} {s['guid']} is {d:.1f} yd from the pull's own units "
                                f"and may join the fight (want {join_warn_yd:g} or more)")
                        findings.append(Finding(q[0], q[1], kind, 'join', s['guid'], d, 'warning', text))
                # a living patrol lane near the pull's own units: its patroller joins the fight (the walk and stand rules measure from
                # the party). Any lane of a patroller this row owns is exempt here; it stays alive for later rows until its last patroller dies.
                for pid, lsegs in lane_segs.items():
                    if pid in own_lanes or not alive(lane_end.get(pid), q):
                        continue
                    d = min((_seg_point_z(p, c, e, dz) for p in base for c, e in lsegs), default=1e9)
                    jkey = (q[0], q[1], 'join', pid)
                    fl = waive.get(jkey, (None,))[0]
                    if used_pins is not None and jkey in waive and d < join_warn_yd:
                        used_pins.add(jkey)
                    unpulled = lane_end.get(pid) is None and not unpulled_lanes
                    if d < join_error_yd and (fl is None or d < fl) and not unpulled:
                        text = (f"leg {q[0]} seq {q[1]} {kind}: the living lane {pid} passes {d:.1f} yd from the pull's own units "
                                f"and its patroller joins the fight (want {join_error_yd:g} or more)")
                        findings.append(Finding(q[0], q[1], kind, 'join', pid, d, 'error', text))
                    elif d < join_warn_yd and (fl is None or d < fl):
                        text = (f"leg {q[0]} seq {q[1]} {kind}: the {'UNPULLED ' if unpulled else 'living '}lane {pid} passes {d:.1f} yd from "
                                f"the pull's own units and its patroller may join the fight (want {join_warn_yd:g} or more)")
                        findings.append(Finding(q[0], q[1], kind, 'join', pid, d, 'warning', text))
            if not is_stand:
                pos, pos_row, alt_pos, alt_row = here, q, None, None
    return findings


def clearance(steps, units, map_id, walk_yd=15.0, walk_error_yd=10.0, stand_yd=25.0, hops=None, waive=None, neutral=(), scope=None,
              dz=8.0, spawn_data=None, walk_lane_yd=None, walk_lane_error_yd=None, stand_lane_yd=None, roam_yd=15.0,
              unpulled_lanes=False, rest_yd=None, rest_error_yd=None, pull_walk_yd=None, pull_walk_error_yd=None,
              join_error_yd=16.5, join_warn_yd=25.0, used_pins=None, ahead=None, mate_yd=None):
    """(errors, warnings): lists of strings, see the module text. A walk or rest closer than `walk_error_yd` (10) to a living unit
    or lane is an error, closer than `walk_yd` (15) a warning (`walk_lane_*`, `rest_*`, `pull_walk_*` set other distances); a stand
    closer than `stand_yd` (25) is an error. A joiner (a living unit the pull row does not own) within `join_error_yd` (16.5, 3D) of a
    pull's own units is an error on that row, within `join_warn_yd` (25) a warning. A lane no row pulls is only ever a WARNING unless
    `unpulled_lanes=True`: print them with `print_warnings`. `used_pins` (a set, optional) receives the key of every waiver a finding needed."""
    findings = clearance_findings(
        steps, units, map_id, walk_yd=walk_yd, walk_error_yd=walk_error_yd, stand_yd=stand_yd, hops=hops, waive=waive,
        neutral=neutral, scope=scope, dz=dz, spawn_data=spawn_data, walk_lane_yd=walk_lane_yd,
        walk_lane_error_yd=walk_lane_error_yd, stand_lane_yd=stand_lane_yd, roam_yd=roam_yd,
        unpulled_lanes=unpulled_lanes, rest_yd=rest_yd, rest_error_yd=rest_error_yd, pull_walk_yd=pull_walk_yd,
        pull_walk_error_yd=pull_walk_error_yd, join_error_yd=join_error_yd, join_warn_yd=join_warn_yd,
        used_pins=used_pins, ahead=ahead, mate_yd=mate_yd)
    return ([f.text for f in findings if f.level == 'error'],
            [f.text for f in findings if f.level == 'warning'])


def scope_rows(*ranges):
    """A `scope` that limits the check to the rows a plan PR changes: each range is a leg (`2`) or `(leg, first_seq, last_seq)`,
    e.g. `scope=scope_rows(0, (2, 40, 73))` is all of leg 0 and seq 40-73 of leg 2."""
    spans = [(r, 0, 10 ** 9) if isinstance(r, int) else (r[0], r[1], r[2]) for r in ranges]
    return lambda q: any(leg == q[0] and lo <= q[1] <= hi for leg, lo, hi in spans)


def load_pins(path):
    """The `waive` dict of a per-plan pins file (the format Dire Maul West uses): lines starting with `#` are comments, the header
    line is `leg seq kind id floor_yd class reason` (tab separated), then one pin per line. `kind` is `pack`, `lane` or `join` (a joiner),
    `id` the spawn guid or path id, `floor_yd` the distance the pin holds down to (a closer finding is an error again) and `reason`
    why it is accepted. Returns {(leg, seq, kind, id): (floor_yd, reason)}."""
    pins = {}
    with open(path, encoding='utf-8') as f:
        for n, line in enumerate(f, 1):
            if line.startswith('#') or not line.strip():
                continue
            cols = line.rstrip('\n').split('\t')
            if cols[0] == 'leg':
                continue
            if len(cols) < 7 or cols[2] not in ('pack', 'lane', 'join') or not cols[6].strip():
                raise ValueError(f'{path}:{n}: want leg, seq, kind (pack|lane|join), id, floor_yd, class, reason')
            pins[(int(cols[0]), int(cols[1]), cols[2], int(cols[3]))] = (float(cols[4]), cols[6])
    return pins


def unused_pins(pins, steps, units, map_id, **kw):
    """The pins no finding needs any more (delete them): run `clearance` with `used_pins` and return the rest."""
    used = set()
    clearance(steps, units, map_id, waive=pins, used_pins=used, **kw)
    return sorted(set(pins) - used)


def clearance_errors(*args, **kw):
    """The errors of `clearance` (the warnings are dropped: call `clearance` and `print_warnings` to see them)."""
    return clearance(*args, **kw)[0]


def print_warnings(warnings, out=None):
    """Print every warning (an unpulled patrol lane near a walk, rest or stand: lane id, distance, row) so the plan's author sees it."""
    for w in warnings:
        print('WARNING plan_clearance:', w, file=out or sys.stderr)


USAGE = ('usage: plan_clearance.py <plan>... [--pins FILE] [--scope 0,2:40-73]\n\n'
         'Check the rows of each plan after its migrations: errors and warnings.\n'
         '  --pins FILE    per-plan pins file (load_pins format: waived findings with a floor and a reason)\n'
         '  --scope RANGES comma-separated legs (`2`) or `leg:first-last` seq spans (`2:40-73`)\n'
         'Exit status: 0 on warnings only, 1 on an unwaived error.')


def main(argv=None):
    # python3 plan_clearance.py <plan> [--pins FILE] [--scope 0,2:40-73]: the rows of one plan after its migrations, errors and warnings
    import test_plan_rows_forever as T
    argv = list(sys.argv[1:] if argv is None else argv)
    if any(a in ('-h', '--help') for a in argv):
        print(USAGE)
        return 0
    opt = {k: argv.pop(argv.index(k) + 1) for k in ('--pins', '--scope') if k in argv}
    argv = [a for a in argv if a not in ('--pins', '--scope')]
    ranges = []
    for part in (opt.get('--scope') or '').split(','):
        if part:
            leg, _, span = part.partition(':')
            ranges.append((int(leg), *map(int, span.split('-'))) if span else int(leg))
    shipped = T.shipped()
    failed = False
    for name in argv:
        _path, mp = shipped[name]
        steps, units = T.final_plan(name)
        errs, warns = clearance(steps, units, mp,
                                waive=load_pins(opt['--pins']) if '--pins' in opt else None,
                                scope=scope_rows(*ranges) if ranges else None)
        print(f'{name}: {len(errs)} errors, {len(warns)} warnings')
        for e in errs:
            print('  ERROR', e)
        print_warnings(warns)
        failed = failed or bool(errs)
    return 1 if failed else 0   # a warning-only run exits 0, an unwaived error exits 1


if __name__ == '__main__':
    sys.exit(main())
