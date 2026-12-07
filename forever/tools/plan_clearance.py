#!/usr/bin/env python3
"""Plan clearance check (TBF #1004, round 2): for any dungeon plan, in plan order, every walk and every stand against every pack
and every patrol lane that is still alive at that row.

    errors = clearance_errors(steps, units, 329)      # steps {(leg, seq): row}, units [row]: the whole plan, every leg, in order

Liveness (plan order, legs ascending, seq ascending): a spawn dies at the first pull row whose unit rows stand on it (same entry,
within 0.6 yd); a spawn no row owns stays alive for the whole plan. A patrol lane (a waypoint path) is alive until the row that
pulls the last of the patrollers on it. Pool alternates (guid >= 25000000) share a twin's position and are left out.

For every position row inside `scope` (default: every row):
  * a `move` row (a walk): the hop from the party's last spot (the previous move or boss row; a stand pull does not move the
    party) to the row (and the walk into a plain pull, which is a walk into its own pack: the pull's own units and lanes are left out) is sampled every `step_yd` and must stay `walk_yd` (default 15) or more from every living pack unit on the
    same storey (z within `dz`) and from every living lane (lane points every `step_yd`, same storey); distances are 3D. The hop is the navmesh walk
    when `hops` has it ({(leg, seq): [(x, y, z)]}), else the straight line;
  * a stand (the `move` right before a stand pull, flag 8192, with at most a rest between): the point must stay `stand_yd`
    (default 25) or more from every living pack unit and lane except the pull's own units and their lanes (the stand rules own
    those: 22-30 yd from the pack, 6-26 yd from the lane).
`walk_lane_yd` and `stand_lane_yd` set other lane distances than the packs' (a plan whose lanes weave between its packs).
A walk that ends in a pull (a plain pull walks into its own pack) is not held to that pull's own units and lanes either.
`waive` maps (leg, seq, 'pack' or 'lane', spawn guid or path id) to (floor_yd, reason): the finding is accepted while the distance
stays at `floor_yd` or more (a waiver is a recorded exception with a floor, never a blank cheque). `neutral` entries are in no
pull and ignored. `spawn_data` (spawns, paths) replaces the map's committed lists (tests).
"""
import collections
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import plan_rows_forever as P  # noqa: E402

STAND_PULL_FLAG = 8192
POOL_GUID = 25000000
OWN_TOL_YD = 0.6


def sample(poly, step_yd=1.0):
    """The points of a polyline every `step_yd` (the ends included)."""
    out = []
    for i in range(len(poly) - 1):
        a, b = poly[i], poly[i + 1]
        n = max(1, int(math.dist(a, b) / step_yd))
        out += [tuple(a[j] + (b[j] - a[j]) * t / n for j in range(3)) for t in range(n)]
    if poly:
        out.append(tuple(poly[-1]))
    return out


def lane_points(nodes, step_yd=1.0):
    """A closed lane's points every `step_yd` (a lane of one node is that node)."""
    return sample(list(nodes) + [nodes[0]], step_yd) if len(nodes) > 1 else [tuple(nodes[0])]


def owners_of(units, spawns):
    """({guid: (leg, seq)} of the first pull row whose unit rows stand on each spawn, {(leg, seq): [guid]})."""
    by_entry = collections.defaultdict(list)
    for s in spawns:
        by_entry[s['entry']].append(s)
    owner, per_row = {}, collections.defaultdict(list)
    for u in sorted(units, key=lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))):
        best = None
        for s in by_entry.get(int(u['entry']), ()):
            d = math.hypot(s['x'] - float(u['x']), s['y'] - float(u['y']))
            if d <= OWN_TOL_YD and (best is None or d < best[0]):
                best = (d, s['guid'])
        if best is None:
            continue
        key = (int(u['leg']), int(u['seq']))
        per_row[key].append(best[1])
        owner.setdefault(best[1], key)
    return owner, per_row


def clearance_errors(steps, units, map_id, walk_yd=15.0, stand_yd=25.0, hops=None, waive=None, neutral=(), scope=None,
                     step_yd=1.0, dz=8.0, spawn_data=None, walk_lane_yd=None, stand_lane_yd=None):
    """Every finding (a list of strings) of the walk and stand rules, see the module text. `walk_lane_yd` and `stand_lane_yd` (default:
    `walk_yd`, `stand_yd`) set the lane distances apart from the packs' when a plan's lanes cannot all be given the pack distance."""
    walk_lane_yd = walk_yd if walk_lane_yd is None else walk_lane_yd
    stand_lane_yd = stand_yd if stand_lane_yd is None else stand_lane_yd
    spawns, paths = spawn_data or P.read_spawns(map_id)
    neutral = set(neutral)
    spawns = [s for s in spawns if s['guid'] < POOL_GUID and s['entry'] not in neutral]
    waive = waive or {}
    hops = hops or {}
    owner, per_row = owners_of(units, spawns)
    by_guid = {s['guid']: s for s in spawns}
    packs = [s for s in spawns if not s['path'] or s['path'] not in paths]
    lane_pts = {pid: lane_points(nodes, step_yd) for pid, nodes in paths.items()}
    # a lane dies with its last patroller; a patroller no row owns keeps it for the whole plan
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
    errors = []

    def alive(o, q):
        return o is None or o > q

    def check(q, points, limit, lane_limit, skip_guids, skip_lanes, what):
        far = max(limit, lane_limit)
        lo = [min(p[i] for p in points) - far for i in (0, 1)]
        hi = [max(p[i] for p in points) + far for i in (0, 1)]
        for s in packs:
            if s['guid'] in skip_guids or not alive(owner.get(s['guid']), q):
                continue
            if not (lo[0] <= s['x'] <= hi[0] and lo[1] <= s['y'] <= hi[1]):
                continue
            best = min((math.dist((s['x'], s['y'], s['z']), p) for p in points if abs(p[2] - s['z']) <= dz), default=1e9)
            floor = waive.get((q[0], q[1], 'pack', s['guid']), (None,))[0]
            if best < limit and (floor is None or best < floor):
                errors.append(f"leg {q[0]} seq {q[1]} {what}: {best:.1f} yd from the living {s['entry']} {s['guid']} (want {limit:.0f} or more)")
        for pid, pts in lane_pts.items():
            if pid in skip_lanes or not alive(lane_end.get(pid), q):
                continue
            best = 1e9
            for lp in pts:
                if not (lo[0] <= lp[0] <= hi[0] and lo[1] <= lp[1] <= hi[1]):
                    continue
                for p in points:
                    if abs(p[2] - lp[2]) <= dz:
                        d = math.dist(lp, p)
                        if d < best:
                            best = d
            floor = waive.get((q[0], q[1], 'lane', pid), (None,))[0]
            if best < lane_limit and (floor is None or best < floor):
                errors.append(f"leg {q[0]} seq {q[1]} {what}: {best:.1f} yd from the living lane {pid} (want {lane_limit:.0f} or more)")

    pos = None
    for q in sorted(steps):
        r = steps[q]
        here = (float(r['x']), float(r['y']), float(r['z']))
        kind = r['kind']
        if kind == 'move':
            # the pull this move leads into (rest rows between are skipped): a stand when it is a stand pull right behind
            n_pull, k2 = None, 1
            while (q[0], q[1] + k2) in steps and steps[(q[0], q[1] + k2)]['kind'] == 'rest':
                k2 += 1
            nr = steps.get((q[0], q[1] + k2))
            if nr is not None and nr['kind'] == 'pull':
                n_pull = (q[0], q[1] + k2)
            own = tuple(per_row.get(n_pull, ())) if n_pull else ()
            own_lanes = tuple(by_guid[g]['path'] for g in own if g in by_guid and by_guid[g]['path'])
            is_stand = bool(n_pull and int(nr['flags']) & STAND_PULL_FLAG)
            if scope is None or scope(q):
                if pos is not None and math.dist(pos, here) > 0.5:
                    check(q, sample(hops.get(q) or [pos, here], step_yd), walk_yd, walk_lane_yd, own, own_lanes, 'walk')
                if is_stand:
                    check(q, [here], stand_yd, stand_lane_yd, own, own_lanes, 'stand')
            pos = here
        elif kind == 'boss':
            pos = here
        elif kind == 'pull' and not int(r['flags']) & STAND_PULL_FLAG:
            # a plain pull: the party walks into the pack, so the walk is sampled too, minus the pull's own units and lanes
            if (scope is None or scope(q)) and pos is not None and math.dist(pos, here) > 0.5:
                own = tuple(per_row.get(q, ()))
                own_lanes = tuple(by_guid[g]['path'] for g in own if g in by_guid and by_guid[g]['path'])
                check(q, sample(hops.get(q) or [pos, here], step_yd), walk_yd, walk_lane_yd, own, own_lanes, 'walk into the pull')
            pos = here
    return errors
