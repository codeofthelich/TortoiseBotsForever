#!/usr/bin/env python3
"""Tests of the dungeon plans the module ships in forever/sql/world (forever/sql/world/*_tortoisebots_plan_*.sql).

For every plan (its newest file, when an older one is superseded):
  * its plan row names a map of `EXPECTED_MAPS` (the dungeon-reference page's list), and the header line's leg, step,
    pull and unit counts are the rows actually in the file (the counts round-trip);
  * its legs are numbered 0.., have a non-empty unique name, its steps are 0.. inside every leg and start at leg 0
    seq 0, and every unit row sits on a step of its plan;
  * `.tb plan check`'s match (TbPlanMatch.h: 5 yd matched, 15 yd near, one-to-one) finds every unit row among the
    committed spawn list of its map (forever/data/plans/spawns-map<N>.tsv);
  * a pull step has a unit row, unless every entry of it has no spawn on the map (a script summons the pack);
  * the text columns fit the plan tables' columns (the live updater refuses a longer text, MySQL error 1406).

The rows then go through the loader's own checks (tools/test_dungeon_plan_rows.cpp: ParsePlanStepRowKind,
ParsePlanEntries, DungeonPlanTable::AddStep) and through the real plan table and start resolver
(forever/tools/test_plan_start.cpp): every plan loads and its first leg starts at step 0.

The Turtle-route plans (TBF #546) are also regenerated from their data/sql source by plan_rows_forever.py
--from-steps and compared byte for byte with the shipped file, so the commits stay the tool's output.

usage: python3 forever/tools/test_plan_rows_forever.py        (exit 0 = PASS)"""
import collections
import glob
import math
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import plan_rows_forever as P  # noqa: E402
import plan_clearance as PC  # noqa: E402

ROOT = os.environ.get('TORTOISEBOTS_ROOT') or os.path.dirname(HERE)  # .../forever
REPO = os.path.dirname(ROOT)                  # the checkout
PLAN_FILES = sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_*.sql')))
WIDTH = {('ai_dungeon_plan', 'plan'): 32, ('ai_dungeon_plan', 'source'): 64, ('ai_dungeon_plan', 'comment'): 255,
         ('ai_dungeon_leg', 'name'): 32, ('ai_dungeon_leg', 'comment'): 255, ('ai_dungeon_step', 'kind'): 16,
         ('ai_dungeon_step', 'entries'): 255, ('ai_dungeon_step', 'comment'): 255,
         ('ai_dungeon_step_unit', 'role'): 8, ('ai_dungeon_step_unit', 'comment'): 255,
         ('ai_dungeon_boss', 'name'): 64}
ROLES = {'pack', 'boss', 'first', 'patrol'}
KINDS = {'move', 'move_direct', 'move_hop_exact', 'pull', 'boss', 'loot', 'open', 'open_proof', 'use_item', 'wait_object',
         'wait_clear', 'rest', 'ritual', 'hold', 'gossip', 'use_on'}

# Every plan the Forever install ships, and its map (docs/play/dungeon-reference.md).
EXPECTED_MAPS = {
    'ragefire_chasm': 389, 'wailing_caverns': 43, 'deadmines': 36, 'blackfathom_deeps': 48, 'blackrock_depths': 230,
    'dire_maul_east': 429, 'dire_maul_north': 429, 'gnomeregan': 90, 'lower_blackrock_spire': 229,
    'maraudon_orange': 349, 'maraudon_purple': 349, 'razorfen_downs': 129, 'razorfen_kraul': 47,
    'scarlet_armory': 189, 'scarlet_graveyard': 189, 'scarlet_library': 189, 'scholomance': 289,
    'stormwind_stockade': 34, 'stratholme_live': 329, 'shadowfang_keep': 33,
    # TBF #546: the remaining classic dungeons and the raids.
    'uldaman': 70, 'sunken_temple': 109, 'dire_maul_west': 429, 'stratholme_undead': 329, 'scarlet_cathedral': 189,
    'zulfarrak': 209, 'molten_core': 409, 'blackwing_lair': 469, 'onyxias_lair': 249, 'naxxramas': 533,
    'ruins_of_ahnqiraj': 509, 'temple_of_ahnqiraj': 531, 'zul_gurub': 309,
    # TBF #279: the first plan for a new WoW Forever instance.
    'ruins_of_lordaeron': 2999,
}

# The Turtle-route plans: the data/sql export each was derived from, and the source text in its plan row.
FROM_STEPS = {
    'uldaman': ('data/sql/world/20261104160000_world.sql', 'turtle-agent ca6fb6d dungeons/uldaman.json'),
    'sunken_temple': ('data/sql/world/20261025000300_world.sql', 'turtle-agent ad23bbb dungeons/sunken_temple.json'),
    'dire_maul_west': ('data/sql/world/20261104050000_world.sql', 'turtle-agent 4ea1333 dungeons/dire_maul_west.json'),
    'stratholme_undead': ('data/sql/world/20261104030000_world.sql', 'turtle-agent 1b9a5c6 dungeons/stratholme_undead.json'),
    'scarlet_cathedral': ('data/sql/world/20261104160000_world.sql', 'turtle-agent ca6fb6d dungeons/scarlet_cathedral.json'),
    'zulfarrak': ('data/sql/world/20261102190000_world.sql', 'turtle-agent 2f8583e dungeons/zulfarrak.json'),
    'molten_core': ('data/sql/world/20261104030000_world.sql', 'turtle-agent 1b9a5c6 dungeons/molten_core.json'),
    'blackwing_lair': ('data/sql/world/20261104030000_world.sql', 'turtle-agent 1b9a5c6 dungeons/blackwing_lair.json'),
    'onyxias_lair': ('data/sql/world/20261111090100_world.sql', 'turtle-agent 143052b9 dungeons/onyxias_lair.json'),
    'naxxramas': ('data/sql/world/20261104160000_world.sql', 'turtle-agent ca6fb6d dungeons/naxxramas.json'),
    'ruins_of_ahnqiraj': ('data/sql/world/20261104160000_world.sql', 'turtle-agent ca6fb6d dungeons/ruins_of_ahnqiraj.json'),
    'temple_of_ahnqiraj': ('data/sql/world/20261104030000_world.sql', 'turtle-agent 1b9a5c6 dungeons/temple_of_ahnqiraj.json'),
    'zul_gurub': ('data/sql/world/20261114140000_world.sql', 'turtle-agent 766d9b34 dungeons/zul_gurub.json'),
}


def shipped():
    """{plan: (path, map)}: the newest file of every plan (an older file is superseded by name order).
    A later migration that only updates a plan's rows (no ai_dungeon_plan row of its own) is not a plan."""
    out = {}
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_*.sql'))):
        with open(path, encoding='utf-8') as f:
            text = f.read()
        table = P.parse_sql(text)
        if 'ai_dungeon_plan' not in table:
            continue
        row = table['ai_dungeon_plan'][1][0]
        name = row['plan']
        if name not in out or path > out[name][0]:
            out[name] = (path, int(row['map']))
    return out


def read_plan(path):
    with open(path, encoding='utf-8') as f:
        return P.parse_sql(f.read())


def header_counts(path, name):
    """(legs, steps, pulls, units) from the file's `-- <name>: map N, ...` line, or None."""
    head = None
    for line in open(path, encoding='utf-8'):
        if line.startswith(f'-- {name}: map '):
            head = line
            break
    if not head:
        return None
    m = re.match(r'-- \S+: map \d+, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head.strip())
    return tuple(int(x) for x in m.groups()) if m else None


def check(path, map_id):
    errs = []
    T = read_plan(path)
    plan = T['ai_dungeon_plan'][1][0]
    name = plan['plan']
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T.get('ai_dungeon_step_unit', (None, []))[1]
    legs = sorted(int(l['leg']) for l in T['ai_dungeon_leg'][1])

    for (t, c), w in WIDTH.items():
        for r in T.get(t, (None, []))[1]:
            if c in r and isinstance(r[c], str) and len(r[c]) > w:
                errs.append(f'{t}.{c} is {len(r[c])} characters (column {w}): {r[c][:40]}...')
    if plan['plan'] not in EXPECTED_MAPS:
        errs.append(f"plan {name}: not in the dungeon-reference list")
    elif map_id != EXPECTED_MAPS[name]:
        errs.append(f"plan {name}: map {map_id}, the reference lists {EXPECTED_MAPS[name]}")
    for s in steps.values():
        if s['kind'] not in KINDS:
            errs.append(f"unknown step kind {s['kind']} at leg {s['leg']} seq {s['seq']}")
    if not legs or legs != list(range(len(legs))):
        errs.append(f'legs are not numbered 0..{len(legs) - 1}: {legs}')
    names = [l['name'] for l in T['ai_dungeon_leg'][1]]
    if len(set(names)) != len(names) or any(not n for n in names):
        errs.append('leg names are not unique and non-empty')
    if not steps:
        errs.append('no steps')
    else:
        if min(steps) != (0, 0):
            errs.append(f'first step is {min(steps)}, not leg 0 seq 0')
        for leg in legs:
            seqs = sorted(s for (l, s) in steps if l == leg)
            if not seqs:
                errs.append(f'leg {leg} has no step')
            elif seqs != list(range(len(seqs))):
                errs.append(f'leg {leg}: steps are not numbered 0..{len(seqs) - 1}')
        if min(steps)[0] != 0:
            errs.append('the first step is not on leg 0')
    counts = header_counts(path, name)
    # The exporter writes the count line; the whole-plan generator (wc_plan_rows.py) does not, and the loader/start checks
    # below still cover it.
    if counts is not None:
        pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
        want = (len(legs), len(steps), pulls, len(units))
        if counts != want:
            errs.append(f'header says legs/steps/pulls/units {counts}, the rows are {want}')

    for u in units:
        if (int(u['leg']), int(u['seq'])) not in steps:
            errs.append(f"unit row leg {u['leg']} seq {u['seq']} has no step")
        if u['role'] not in ROLES:
            errs.append(f"unit row role {u['role']!r} is not pack/boss/first/patrol")

    spawns, paths = P.read_spawns(map_id)
    by_entry = {}
    for s in spawns:
        by_entry.setdefault(s['entry'], []).append(s)
    pairs = []
    for i, u in enumerate(units):
        if not by_entry.get(u['entry']):
            # A summoned creature has no spawn row: the plan check marks its unit optional (TbPlanMatch UnitCheck::optional).
            continue
        for s in by_entry[u['entry']]:
            d = math.dist((u['x'], u['y'], u['z']), (s['x'], s['y'], s['z']))
            if d <= P.NEAR_YD:
                pairs.append((d, i, s['guid']))
    pairs.sort()
    got, used = {}, set()
    for d, i, g in pairs:
        if i not in got and g not in used:
            got[i] = d
            used.add(g)
    # a patrol row may share its own step's pack spawn (TbPlanMatch pass 3)
    for i, u in enumerate(units):
        if i in got or u['role'] != 'patrol':
            continue
        if any(j in got and v['role'] != 'patrol' and (v['leg'], v['seq'], v['entry']) == (u['leg'], u['seq'], u['entry'])
               and math.dist((u['x'], u['y'], u['z']), (v['x'], v['y'], v['z'])) <= P.NEAR_YD for j, v in enumerate(units)):
            got[i] = 0.0
    for i, u in enumerate(units):
        if i not in got and by_entry.get(u['entry']):
            errs.append(f"unit row leg {u['leg']} seq {u['seq']} idx {u['idx']} {u['role']} {u['entry']} matches no free spawn")

    for s in steps.values():
        c = str(s['comment'])
        if s['kind'] == 'move' and c.startswith('pull group ') and c.endswith(' approach'):
            group = c[:-len(' approach')]
            if not any(t['leg'] == s['leg'] and t['kind'] == 'pull' and
                       re.match(rf"{re.escape(group)}(;|$)", str(t['comment'])) for t in steps.values()):
                errs.append(f"approach move leg {s['leg']} seq {s['seq']} leads to {group}, which is not in the plan")
        if s['kind'] == 'pull' and not any((u['leg'], u['seq']) == (s['leg'], s['seq']) for u in units):
            # No unit row is right for a pack a script summons (no spawn at all) and for a re-pull (every spawn within
            # reach is already taken by an earlier step). A free spawn within the pull's own reach with no unit row is
            # the data bug this catches.
            reach = max(float(s['radius']), 10.0)
            free = [sp for e in (int(x) for x in str(s['entries']).split(',') if x.strip())
                    for sp in by_entry.get(e, []) if sp['guid'] not in used
                    and math.dist((s['x'], s['y'], s['z']), (sp['x'], sp['y'], sp['z'])) <= reach]
            if free:
                errs.append(f"pull step leg {s['leg']} seq {s['seq']} has no unit row but a free spawn is within {reach:.0f} yd")
    if plan['plan'] == 'shadowfang_keep':
        # the courtyard gossip rows the script adds (the exporter refuses gossip): one per team, right before the door's
        # wait, each naming the door, so the party's own row talks and the other one is skipped
        w = next((t for t in steps.values() if t['kind'] == 'wait_object' and t['entry'] == 18895), None)
        before = [steps.get((int(w['leg']), int(w['seq']) - k)) for k in (1, 2)] if w else []
        got = {(t['entry'], t['param'], t['flags'], t['door']) for t in before if t}
        if got != {(3850, 1, 2, 18895), (3849, 1, 4, 18895)}:
            errs.append('shadowfang_keep: no per-team gossip rows (3850 flags 2, 3849 flags 4, door 18895) right before '
                        'the Courtyard Door wait')
        # live run 5 paused on this stables yard point: it is off this world's navmesh
        if any(t['kind'] == 'move' and abs(t['x'] + 260.549) < 0.01 and abs(t['y'] - 2283.210) < 0.01 for t in steps.values()):
            errs.append('shadowfang_keep: leg 5 still walks to -260.5 2283.2 (off the navmesh)')
        # live runs 2 and 6 paused on this gallery ledge point: no navmesh route reaches it
        if any(t['kind'] == 'move' and abs(t['x'] + 233.333) < 0.01 and abs(t['y'] - 2133.333) < 0.01 and abs(t['z'] - 83.402) < 0.05
               for t in steps.values()):
            errs.append('shadowfang_keep: a leg still walks to the gallery ledge -233.3 2133.3 83.4 (no navmesh route)')
    if plan['plan'] == 'razorfen_kraul':
        # live runs 2026-12-03 (#829): the leg 4 ledge moves at z 77.8 -> 73.1 have no floor in this world (the mesh floor under
        # them is z 108 -> 90) and the pack's pocket has no link from there; the hop loop paused at the cap three times
        if any(t['kind'] == 'move' and 1970 < t['x'] < 1990.5 and 1796 < t['y'] < 1802 and 73 < t['z'] < 78 for t in steps.values()):
            errs.append('razorfen_kraul: leg 4 still walks the pull group 9 ledge moves (no floor under them in this world)')
        # live runs 2026-12-03 round 2: the party ends leg 4 in the rotthorn pocket and the leg 5 'to' is the den entry
        # 189 yd away; the straight row is no walk from there (the hop loop paused 195 yd out), so the tail of leg 4 walks
        # the den corridor instead, every hop a sight line
        order = [t for _k, t in sorted(steps.items()) if _k[0] in (4, 5)]
        pull = max(i for i, t in enumerate(order) if t['leg'] == 4 and t['kind'] == 'pull')
        den = next(i for i, t in enumerate(order) if t['leg'] == 5 and t['seq'] == 0)
        chain = order[pull:den + 1]
        hops = [math.dist((a['x'], a['y'], a['z']), (b['x'], b['y'], b['z'])) for a, b in zip(chain, chain[1:])]
        if len(chain) < 2 or max(hops) > 60.0:
            errs.append('razorfen_kraul: the leg 4 -> leg 5 walk hops %.0f yd (the pocket to the den entry is no walk from '
                        'there: the tail of leg 4 must use the den corridor points)' % (max(hops) if hops else 0.0))
        # round 3: the corridor waypoint 2110.1 1827.2 stands 5.2 and 6.6 yd from the leg 8 pull group 0 spawns and leg 8
        # is not cleared yet, so the walk aggroed that pack mid-move. The corridor is the only way in: the pack is pulled
        # on the way in, right before that waypoint, and leg 8's own pull row stays (its units gone, it clears at once).
        pack = [(2105.500, 1822.470, 79.892), (2112.360, 1822.530, 80.536)]
        on_the_way = sorted((t for t in steps.values() if t['leg'] in (4, 5)), key=lambda t: (t['leg'], t['seq']))
        hit = next((i for i, t in enumerate(on_the_way)
                    if any(math.dist((t['x'], t['y'], t['z']), p) <= 15.0 for p in pack)), None)
        if hit is None or on_the_way[hit]['kind'] != 'pull' or str(on_the_way[hit]['entries']) != '4623':
            errs.append('razorfen_kraul: the leg 4 -> leg 5 corridor comes within 15 yd of the leg 8 pull group 0 pack on a '
                        '%s step, not a pull of 4623 (the walk would aggro the pack mid-move)'
                        % ('?' if hit is None else on_the_way[hit]['kind']))
        if not any(t['leg'] == 8 and t['kind'] == 'pull' and str(t['comment']) == 'pull group 0' for t in steps.values()):
            errs.append("razorfen_kraul: leg 8's own pull group 0 row is gone (it stays: its pack is cleared on the way in)")
    if plan['plan'] == 'gnomeregan':
        # live runs 2026-12-03/04 (#878): the leg 3 descent's seven pulls (17-35 yd apart) chain their packs when the run
        # leader's own 15-25 yd stand lands between two of them; the party reaches them with the healer at 2-15 % mana.
        # The wall must open with the 7849 pull, then a rest-to-full row, then hold each pack's fight on its own
        # back-off stand: the rest after the 7849 fight is what group 7 opens the wall on.
        leg3 = [t for _k, t in sorted(steps.items()) if _k[0] == 3]
        wall = [t for t in leg3 if t['kind'] == 'pull'
                and re.match(r'pull group (7|8|9|10|11|12|13)(;|$)', str(t['comment']))]
        if len(wall) != 7:
            errs.append('gnomeregan: the wall is %d pull rows, not 7 (pull groups 7-13)' % len(wall))
        else:
            at = leg3.index(wall[0])
            if at < 4 or leg3[at - 1]['kind'] != 'move' or leg3[at - 2]['kind'] != 'rest':
                errs.append('gnomeregan: the wall does not open with the 7849 move and pull, the rest-to-full row, '
                            'then the stand row of its first pull')
            elif not (int(leg3[at - 2]['flags']) & 1048576):
                errs.append('gnomeregan: the rest row before the wall is not a rest to 95 % (flag 1048576)')
            elif not (leg3[at - 3]['kind'] == 'pull' and str(leg3[at - 3]['entries']) == '7849'
                      and int(leg3[at - 3]['flags']) & 8192 and leg3[at - 4]['kind'] == 'move'
                      and str(leg3[at - 4]['comment']).startswith('Mobile Alert System 7849')):
                errs.append('gnomeregan: the Mobile Alert System 7849 is not pulled before the rest and before '
                            'pull group 7\'s stand')
            pos = lambda t: (float(t['x']), float(t['y']), float(t['z']))
            pack = {i: [pos(u) for u in units if (u['leg'], u['seq']) == (p['leg'], p['seq']) and u['role'] == 'pack']
                    for i, p in enumerate(wall)}
            for i, p in enumerate(wall):
                j = leg3.index(p)
                if j == 0 or leg3[j - 1]['kind'] != 'move':
                    errs.append('gnomeregan: %s has no stand row right before it' % p['comment'])
                if not (int(p['flags']) & 8192):
                    errs.append('gnomeregan: %s is not a stand pull (flag 8192)' % p['comment'])
                if not pack[i]:
                    errs.append('gnomeregan: %s has no pack unit row' % p['comment'])
                    continue
                stand = pos(leg3[j - 1]) if j else None
                # the party waits outside the pack's reach and inside the tank's shot; the next pack is out of reach
                near = min(math.dist(stand, q) for q in pack[i]) if stand else 0.0
                if stand and not 15.0 <= near <= 30.0:
                    errs.append('gnomeregan: %s stands %.1f yd from its pack (15-30 yd)' % (p['comment'], near))
                later = [q for t in wall[i + 1:] for q in pack[wall.index(t)]]
                if stand and later and min(math.dist(stand, q) for q in later) < 30.0:
                    errs.append('gnomeregan: %s stands within 30 yd of a pack not cleared yet' % p['comment'])
                others = [q for k in range(len(wall)) if k != i for q in pack[k]]
                if any(math.dist(pos(p), q) <= float(p['radius']) for q in others):
                    errs.append('gnomeregan: %s pulls a pack outside its own (radius %s)' % (p['comment'], p['radius']))
            # pull group 8's 10 yd still covers its own two units (within 4.2 yd) and not the patrol above.
            if max(math.dist(pos(wall[1]), q) for q in pack[1]) > float(wall[1]['radius']):
                errs.append('gnomeregan: pull group 8 leaves its own pack outside its radius')
            # live run 2026-12-04: the Mobile Alert System 7849 that spawns 10.7 yd from pull group 8's centre
            # (guid 20030144) was inside the 14.3 yd radius and joined the fight as a pack member. The row holds
            # 10 yd now: the patrol is outside it and the stand pull's gate waits for its lane instead.
            patrol = [s for s in by_entry.get(7849, [])
                      if abs(s['x'] + 772.734) < 0.01 and abs(s['y'] - 555.942) < 0.01]
            if not patrol:
                errs.append('gnomeregan: the Mobile Alert System spawn at -772.734 555.942 is gone from the spawn list')
            elif math.dist(pos(wall[1]), pos(patrol[0])) <= float(wall[1]['radius']):
                errs.append('gnomeregan: pull group 8 still holds the Mobile Alert System spawn in its radius')
            # That spawn walks a 177 yd loop past the stands of pull groups 8 and 9 (24.2 and 16.1 yd from it):
            # it is pulled alone before the first wall pull it can reach, at its own waypoint 5 (98.3 yd from the
            # nearest wall pack), with a radius that keeps the whole loop inside the patroller listing (radius + 30).
            patrol_pull = next((t for t in leg3 if t['kind'] == 'pull' and str(t['entries']) == '7849'), None)
            if patrol_pull is None:
                errs.append('gnomeregan: no pull row for the Mobile Alert System 7849 (it joins pull group 8 at the wall)')
            else:
                k = leg3.index(patrol_pull)
                stand = leg3[k - 1] if k else None
                if stand is None or stand['kind'] != 'move':
                    errs.append('gnomeregan: the 7849 pull has no stand row right before it')
                elif not (int(patrol_pull['flags']) & 8192):
                    errs.append('gnomeregan: the 7849 pull is not a stand pull (flag 8192)')
                if k != leg3.index(wall[0]) - 3:
                    errs.append('gnomeregan: the 7849 pull is not right before the rest-to-full row and pull '
                                'group 7\'s stand')
                if k < 1 or leg3[k - 1]['kind'] != 'move':
                    errs.append('gnomeregan: the 7849 pull has no move row right before it')
                elif leg3[k + 1]['kind'] != 'rest' or leg3[k + 1]['comment'] != 'rest to the full lines before the wall':
                    errs.append('gnomeregan: the 7849 pull does not come right before the rest-to-full row')
                if stand is not None and stand['kind'] == 'move':
                    wall_units = [q for t in wall for q in pack[wall.index(t)]]
                    if min(math.dist(pos(stand), q) for q in wall_units) < 30.0:
                        errs.append('gnomeregan: the 7849 stand is within 30 yd of a wall pack')
                    path = paths.get(800301440, [])
                    if not path:
                        errs.append('gnomeregan: the 7849 patrol path 800301440 is gone from the path list')
                    elif max(math.dist(pos(patrol_pull), q) for q in path) > float(patrol_pull['radius']) + 30.0:
                        errs.append('gnomeregan: the 7849 pull radius does not keep its whole loop in the patroller listing')
                    others = paths.get(800301430, [])
                    if others and min(math.dist(pos(stand), q) for q in others) < 40.0:
                        errs.append('gnomeregan: the 7849 stand is within 40 yd of the other wall patrol (800301430)')
                rows = [u for u in units if (u['leg'], u['seq']) == (patrol_pull['leg'], patrol_pull['seq'])]
                if len(rows) != 1 or rows[0]['role'] != 'patrol' or int(rows[0]['entry']) != 7849:
                    errs.append('gnomeregan: the 7849 pull does not have exactly one patrol unit row')
                elif patrol and math.dist(pos(rows[0]), pos(patrol[0])) > 0.1:
                    errs.append('gnomeregan: the 7849 patrol unit row is not on its spawn')
            # live run 2026-12-04: a 6232 of pull group 10's pack (16.5 yd from pull group 11's centre, 10.9 yd
            # from its stand) was left alive and joined pull group 11 as a second pack. The wait_clear row right
            # after pull group 10 holds the party until it is dead; pull group 11's own pack stays outside 12 yd.
            j10 = leg3.index(wall[3])
            row = leg3[j10 + 1] if j10 + 1 < len(leg3) else None
            if row is None or row['kind'] != 'wait_clear':
                errs.append('gnomeregan: no wait_clear row right after pull group 10')
            elif pos(row) != pos(wall[3]) or float(row['radius']) != 12.0:
                errs.append('gnomeregan: the wait_clear after pull group 10 is not at its pack centre with 12 yd')
            elif min(math.dist(pos(row), q) for q in pack[4]) <= 12.0:
                errs.append('gnomeregan: the wait_clear after pull group 10 reaches pull group 11\'s own pack')
            # live runs 2026-12-06 (#919, 881e): the run stopped at pull group 9 (step 159), three death rounds in both
            # tries, the deaths 100+ yd from the stand where the party started. From the stand at -774 572 the pack's
            # nearest 6212 stood 23.0 yd off and the Dark Iron Agent that walks path 800303410 stood 23.3 yd off at the
            # nearest point of its loop: 12.8 yd BELOW the stand's floor (z -303.8), 247 yd by the mesh (forever
            # path-check, map 90: stand -> its waypoint at -755.2 575.8 -303.8), so the party sees it but never meets
            # it the way it walks. The stand moves to the west edge of the ramp, 17.6 yd from the pack's nearest 6212 and
            # 23.9 yd from that loop; the pack is the nearest 6212 by more than 5 yd, on the pack's own floor.
            # Mesh facts of the new stand (-775.8 578.0 -290.43, forever path-check map 90, every hop one straight
            # complete path): from pull group 8's stand 42.6 yd, to the pack's nearest 6212 17.5 yd, to pull group 10's
            # stand 29.2 yd.
            stand9 = leg3[leg3.index(wall[2]) - 1]
            pack9 = pack[2]
            if not pack9:
                errs.append('gnomeregan: pull group 9 has no pack unit rows')
            else:
                if any(abs(float(stand9['z']) - q[2]) > 3.0 for q in pack9):
                    errs.append('gnomeregan: pull group 9\'s stand is not on its pack\'s floor (z within 3 yd)')
                near9 = min(math.dist(pos(stand9), q) for q in pack9)
                rival = []
                for sp in by_entry.get(6212, []):
                    q = (sp['x'], sp['y'], sp['z'])
                    if q in pack9:
                        continue
                    loop = paths.get(sp['path'], []) if sp['path'] else []
                    if loop:
                        # a patroller: the nearest point of its loop (sampled every ~1 yd)
                        for a, b in zip(loop, loop[1:] + loop[:1]):
                            n = max(1, int(math.dist(a, b)))
                            rival.append((min(math.dist(pos(stand9), tuple(a[i] + (b[i] - a[i]) * t / n for i in range(3)))
                                              for t in range(n + 1)), sp['guid']))
                if not rival:
                    errs.append('gnomeregan: the 6212 patrol loops of the wall are gone from the path list')
                elif min(rival)[0] - near9 < 5.0:
                    errs.append('gnomeregan: pull group 9\'s stand is %.1f yd from its pack and %.1f yd from the loop of '
                                'the 6212 patrol (spawn %d): the patrol must be 5 yd farther than the pack'
                                % (near9, min(rival)[0], min(rival)[1]))
            # Dark Iron Land Mine 8035 is summoned by the 6212 in combat (no spawn on the map): no row names it.
            if any(str(t['entries']).split(',').count('8035') or int(t['entry']) == 8035 for t in steps.values()
                   if t['kind'] in ('pull', 'boss')) or any(int(u['entry']) == 8035 for u in units):
                errs.append('gnomeregan: a row names the Dark Iron Land Mine 8035, which the 6212 summons in combat')
    if plan['plan'] == 'razorfen_kraul':
        # The z 80 platform pack (pull group 10) is pulled from the plan's own platform stand: the 'pull group 20
        # approach' move at 2110.0 1600.0 82.1, 6.2 yd from the row's point and 1.4 yd above the pack's floor, which
        # the plan's route walks up to after the lower floor's packs. Its old place after pull group 9 has no walk up
        # there, so the pull picked the strays of the same entries below the platform (#877).
        platform = [(l, q) for (l, q), t in steps.items() if t['kind'] == 'pull'
                    and str(t['entries']) == '4442,4519,4516' and abs(float(t['x']) - 2104.14) < 0.01
                    and abs(float(t['y']) - 1601.53) < 0.01 and abs(float(t['z']) - 80.71) < 0.01]
        stand = [(l, q) for (l, q), t in steps.items() if l == 0 and t['kind'] == 'move'
                 and str(t['comment']) == 'pull group 20 approach']
        if len(platform) != 1:
            errs.append(f'razorfen_kraul: the z 80 platform pack is not exactly one pull row ({platform})')
        elif len(stand) != 1 or platform[0][0] != 0 or platform[0][1] != stand[0][1] + 1:
            errs.append('razorfen_kraul: the z 80 platform pack is not pulled right after the platform stand move '
                        '(pull group 20 approach at 2110.0 1600.0 82.1)')
        else:
            # Pull group 11's 4516 (2115.3 1580.9) is one pack with the platform pack (19.3 yd from its 4442, same
            # floor): its unit row is the platform row's, and no pull row of its own stands there (live 12-04: pulled
            # alone it woke the platform pack and wiped the party). The row's radius covers the merged spawn.
            lg, ps = platform[0]
            row = steps[platform[0]]
            merged = [(u['leg'], u['seq']) for u in units if u['leg'] == lg and u['seq'] == ps
                      and abs(float(u['x']) - 2115.27) < 0.01 and abs(float(u['y']) - 1580.91) < 0.01
                      and int(u['entry']) == 4516]
            if merged != [(lg, ps)]:
                errs.append('razorfen_kraul: pull group 11\'s 4516 at 2115.3 1580.9 is not one unit row of the '
                            'platform pull (the pack is pulled as one)')
            if any(t['kind'] == 'pull' and abs(float(t['x']) - 2115.27) < 0.01 and abs(float(t['y']) - 1580.91) < 0.01
                   for t in steps.values()):
                errs.append('razorfen_kraul: pull group 11 still has a pull row of its own at 2115.3 1580.9')
            if float(row['radius']) + 0.01 < 23.4:
                errs.append(f"razorfen_kraul: the platform pull's radius {row['radius']} does not reach pull group "
                            f"11's 4516 (23.4 yd from its point)")
            if not any((u['leg'], u['seq']) == platform[0] for u in units):
                errs.append('razorfen_kraul: the z 80 platform pull row carries no unit row')
        # Every move point between the row's old place (after pull group 9) and the stand keeps 15 yd from each pack a
        # later step owns: a walk that passes an unpulled pack aggroes it mid-move. The stand is the platform pack's
        # own pull's, so its distance is the exception.
        if platform:
            lg, ps = platform[0]
            for (l, q), t in sorted(steps.items()):
                if l != 0 or t['kind'] not in ('move', 'move_direct') or not 17 <= q < ps:
                    continue
                later = {(l2, q2) for (l2, q2), u in steps.items()
                         if l2 == l and q2 > q and u['kind'] in ('pull', 'boss')}
                near = [u for u in units if (u['leg'], u['seq']) in later
                        and math.dist((float(t['x']), float(t['y']), float(t['z'])),
                                      (float(u['x']), float(u['y']), float(u['z']))) < 15.0]
                if any((u['leg'], u['seq']) != (lg, ps) for u in near):
                    errs.append(f'razorfen_kraul: leg 0 move seq {q} stands under 15 yd from a pack a later step owns '
                                f'(the walk would aggro an unpulled pack)')
        # The early detour round the lower floor and the east ramp is gone (its moves passed leg 1-3 packs), and the
        # plan's own staircase rows are back.
        if any(t['kind'] in ('move', 'move_direct') and 'pull group 10 approach' in str(t['comment']) for t in steps.values()):
            errs.append('razorfen_kraul: the early platform approach walk is still in the plan')
        for c in ('approach path', 'pull group 20 approach', 'pull group 23 approach'):
            if not any(t['leg'] == 0 and t['kind'] == 'move' and str(t['comment']) == c for t in steps.values()):
                errs.append(f"razorfen_kraul: leg 0 lost the plan's own walk row {c!r}")
        # The stray 4442 at 2036.8 1475.8 keeps its own pull step in leg 1: no walk passes it any more.
        stray = [(l, q) for (l, q), t in steps.items() if t['kind'] == 'pull' and str(t['entries']) == '4442'
                 and abs(float(t['x']) - 2036.76) < 0.1 and abs(float(t['y']) - 1475.77) < 0.1]
        if len(stray) != 1 or stray[0][0] != 1:
            errs.append(f'razorfen_kraul: the stray 4442 at 2036.8 1475.8 is not exactly one leg-1 pull row ({stray})')
    return name, len(units), errs


def test_reanchor_rules():
    """The re-anchor on a made-up map: a pack row 8 yd off takes its spawn; a repeated patrol is dropped; a Turtle-only
    entry is dropped; a pack row 22 yd off is re-anchored (15 < d <= 30)."""
    spawns = [dict(guid=1, entry=10, x=0, y=0, z=0, move=0, path=0), dict(guid=2, entry=11, x=50, y=0, z=0, move=2, path=7),
              dict(guid=3, entry=10, x=100, y=0, z=0, move=0, path=0)]
    paths = {7: [(50, 0, 0), (60, 0, 0)]}
    units = [dict(leg=0, seq=1, idx=0, entry=10, x=8, y=0, z=0, role='pack'),
             dict(leg=0, seq=1, idx=1, entry=11, x=61, y=0, z=0, role='patrol'),
             dict(leg=0, seq=2, idx=0, entry=11, x=61, y=0, z=0, role='patrol'),
             dict(leg=0, seq=2, idx=1, entry=99, x=0, y=0, z=0, role='pack'),
             dict(leg=0, seq=3, idx=0, entry=10, x=122, y=0, z=0, role='pack')]
    log = []
    kept, absent, _ = P.reanchor(dict(map=1), [], units, spawns, paths, log)
    pos = {(u['leg'], u['seq'], u['entry']): (u['x'], u['y']) for u in kept}
    assert pos == {(0, 1, 10): (0, 0), (0, 1, 11): (50, 0), (0, 3, 10): (100, 0)}, pos
    assert absent == {99}, absent
    assert any('same patrol' in l for l in log) and any('re-anchored' in l for l in log), log


def write_tsv(files, path, with_legs):
    """The rows of every plan in one TSV, for test_dungeon_plan_rows.cpp / test_plan_start.cpp."""
    with open(path, 'w') as out:
        for name, (plan_path, _map) in sorted(files.items()):
            T = read_plan(plan_path)
            plan = T['ai_dungeon_plan'][1][0]
            if with_legs:
                out.write('\t'.join(['P', name, str(plan['map']), str(plan.get('cc_priority', '')), str(plan.get('cc_always', '')),
                                     str(plan.get('kill_first', '')), str(plan.get('cc_never', ''))]) + '\n')
                for l in sorted(T['ai_dungeon_leg'][1], key=lambda l: int(l['leg'])):
                    out.write('\t'.join(['L', name, str(l['leg']), l['name']]) + '\n')
            else:
                out.write('\t'.join(['P', name, str(plan['map'])]) + '\n')
            for s in sorted(T['ai_dungeon_step'][1], key=lambda s: (int(s['leg']), int(s['seq']))):
                out.write('\t'.join(['S', name, str(s['leg']), str(s['seq']), s['kind'], str(s['entry']),
                                     f"{float(s['x']):.3f}", f"{float(s['y']):.3f}", f"{float(s['z']):.3f}",
                                     f"{float(s['radius']):.3f}", str(s['item']), str(s['param']), str(s['flags']),
                                     str(s['timeout_s']), str(s['entries'])]) + '\n')


def run_rows_loader(files, work):
    tsv = os.path.join(work, 'rows.tsv')
    write_tsv(files, tsv, with_legs=False)
    binary = os.path.join(work, 'test_dungeon_plan_rows')
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', os.path.join(REPO, 'tools', 'test_dungeon_plan_rows.cpp'),
                    '-o', binary], check=True)
    with open(tsv) as stdin:
        run = subprocess.run([binary], stdin=stdin, capture_output=True, text=True)
    lines = run.stdout.strip().splitlines()
    if run.returncode or not lines or not lines[-1].startswith('rows ') or not lines[-1].endswith(' refused 0'):
        return f"the loader refused rows: {run.stdout.strip()[:600]}"
    return ''


def run_start(files, work):
    tsv = os.path.join(work, 'plans.tsv')
    write_tsv(files, tsv, with_legs=True)
    binary = os.path.join(work, 'test_plan_start')
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-I', REPO,
                    os.path.join(REPO, 'forever', 'tools', 'test_plan_start.cpp'), '-o', binary], check=True)
    run = subprocess.run([binary, tsv], capture_output=True, text=True)
    if run.returncode or 'plan start: PASS' not in run.stdout:
        return f"a plan does not start: {(run.stdout + run.stderr).strip()[:600]}"
    return ''


def test_from_steps_reproduces(shipped_files, work):
    """Every Turtle-route plan is the tool's output for its data/sql source, byte for byte."""
    problems = []
    for plan, (source, src_text) in sorted(FROM_STEPS.items()):
        path = shipped_files.get(plan)
        if not path:
            problems.append(f'{plan}: no shipped file')
            continue
        out = os.path.join(work, f'plan_{plan}.sql')
        # Event replacements derive from immutable Forever exports, rather
        # than replaying the older Turtle route over their prerequisite order.
        import low_plan_events
        if os.path.basename(path[0]) == low_plan_events.OUTPUTS.get(plan):
            low_plan_events.generate(plan, out)
            with open(out, 'rb') as generated, open(path[0], 'rb') as shipped_file:
                if generated.read() != shipped_file.read():
                    problems.append(f'{plan}: low_plan_events.py output differs')
            continue
        run = subprocess.run([sys.executable, os.path.join(HERE, 'plan_rows_forever.py'), '--from-steps',
                              '--plan', plan, '--sql', os.path.join(REPO, source), '--source', src_text, '--out', out],
                             capture_output=True, text=True)
        if run.returncode:
            problems.append(f'{plan}: the exporter failed: {run.stderr.strip()[:300]}')
            continue
        if open(out, 'rb').read() != open(path[0], 'rb').read():
            problems.append(f'{plan}: {path[0]} is not the current output of plan_rows_forever.py --from-steps')
    return problems


def test_unfightable_boss(shipped_files, work):
    """A boss this world spawns unattackable (4542, the Cathedral's Fairbanks) leaves no boss step and no unit row:
    a synthetic plan on map 189 drops its 4542 step (with the step's `first` unit 4540) and renumbers the step after
    it, and the shipped Cathedral plan has no such step while its leg-1 event hold stays."""
    problems = []
    source = os.path.join(work, 'unfightable.sql')
    with open(source, 'w') as out:
        out.write("""INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `cc_priority`, `cc_always`, `kill_first`, `source`, `comment`) VALUES
('unfightable_test', 189, '', '', '', 'test', '');
INSERT INTO `ai_dungeon_leg` (`plan`, `leg`, `name`, `comment`) VALUES
('unfightable_test', 0, 'boss_leg', ''),
('unfightable_test', 1, 'next_leg', '');
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('unfightable_test', 0, 0, 'pull', 0, 876.701, 1322.550, 18.089, 10.000, 0, 0, 0, 0, '4295', 'pull group 0'),
('unfightable_test', 0, 1, 'boss', 4542, 1158.860, 1354.270, 30.389, 0, 0, 0, 0, 0, '4540', 'boss'),
('unfightable_test', 0, 2, 'move', 0, 900.000, 1300.000, 18.000, 0, 0, 0, 0, 0, '', 'out'),
('unfightable_test', 1, 0, 'pull', 0, 889.970, 1376.130, 18.760, 11.900, 0, 0, 0, 0, '4295', 'pull group 0'),
('unfightable_test', 1, 1, 'boss', 3975, 1965.090, -431.607, 6.261, 0, 0, 0, 0, 0, '', 'boss');
""")
    out = os.path.join(work, 'unfightable_out.sql')
    run = subprocess.run([sys.executable, os.path.join(HERE, 'plan_rows_forever.py'), '--from-steps',
                          '--plan', 'unfightable_test', '--sql', source, '--source', 'test', '--out', out],
                         capture_output=True, text=True)
    if run.returncode:
        return [f'synthetic: the exporter failed: {run.stderr.strip()[:300]}']
    if 'dropped boss step leg 0 seq 1: boss 4542 cannot be fought' not in run.stderr:
        problems.append(f'synthetic: the drop is not logged: {run.stderr.strip()[:300]}')
    T = read_plan(out)
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T.get('ai_dungeon_step_unit', (None, []))[1]
    if any(s['kind'] == 'boss' and int(s['entry']) == 4542 for s in steps.values()):
        problems.append('synthetic: the 4542 boss step is still there')
    if any(int(u['entry']) in (4542, 4540) for u in units):
        problems.append('synthetic: a unit row of the dropped boss or its first unit stays')
    if (0, 1) not in steps or steps[(0, 1)]['kind'] != 'move' or (1, 0) not in steps:
        problems.append(f'synthetic: the steps after the drop are not renumbered: {sorted(steps)}')
    # A fightable boss keeps its step and its unit row: the rule is the entry, not the step kind.
    if (1, 1) not in steps or steps[(1, 1)]['kind'] != 'boss' or int(steps[(1, 1)]['entry']) != 3975:
        problems.append('synthetic: the fightable boss step went too')
    if not any(int(u['entry']) == 3975 and u['role'] == 'boss' for u in units):
        problems.append('synthetic: the fightable boss kept no unit row')

    path = shipped_files.get('scarlet_cathedral')
    if not path:
        return problems + ['scarlet_cathedral: no shipped file']
    S = read_plan(path[0])
    steps = {(int(s['leg']), int(s['seq'])): s for s in S['ai_dungeon_step'][1]}
    if any(s['kind'] == 'boss' and int(s['entry']) == 4542 for s in steps.values()):
        problems.append('scarlet_cathedral: the shipped plan still has the 4542 boss step')
    if any(int(u['entry']) == 4542 for u in S.get('ai_dungeon_step_unit', (None, []))[1]):
        problems.append('scarlet_cathedral: the shipped plan still has a 4542 unit row')
    hold = [s for s in steps.values() if int(s['leg']) == 1 and s['kind'] == 'hold']
    if not hold or hold[0]['entries'] != '3976,3977':
        problems.append('scarlet_cathedral: the leg-1 event hold changed')
    return problems


def cathedral_route_problems(path):
    """The Cathedral plan's way in (#959): no pack of a later leg may stand where leg 0's route walks.

    The run's wipe return treats a pull or boss step the party has not reached yet as holding every point within its
    radius plus 10 yd on its floor (DungeonRunPolicy.h PackFootprintAt, kPackClearanceYd = 10, kAggroFloorDz = 12), and a
    Cathedral elite wakes from about 20 yd. A pack still ahead of a leg-0 move point (a later leg-0 pull, any later leg)
    with a unit within 25 yd of it, or with a footprint over it, joins the fight on the way in and holds every point the
    party can be returned to (live run
    smcath-dev-2: 11 deaths at steps 19, 20 and 22, then `wipe return refused: every recent point is held by hostiles`)."""
    problems = []
    T = read_plan(path)
    steps = [dict(s) for s in T['ai_dungeon_step'][1]]
    units = T.get('ai_dungeon_step_unit', (None, []))[1]
    by_step = {}
    for u in units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    dz = 12.0   # kAggroFloorDz
    steps.sort(key=lambda s: (int(s['leg']), int(s['seq'])))
    for k, p in enumerate(steps):
        # (leg 0 seq 0 is the instance entrance, where the plan's first pack stands: its pull is the run's first step.)
        if int(p['leg']) != 0 or p['kind'] != 'move' or int(p['seq']) == 0:
            continue
        # every pack the run has not pulled yet when the party stands on this walk point: the later steps of leg 0 and all later legs
        for s in steps[k + 1:]:
            if s['kind'] not in ('pull', 'boss'):
                continue
            where = f"leg {s['leg']} seq {s['seq']} ({s['entries'] or s['entry']}) from the leg-0 walk point {int(p['seq'])}"
            if abs(float(s['z']) - float(p['z'])) <= dz and math.dist(pos(s), pos(p)) <= float(s['radius']) + 10.0:
                problems.append(f"{where}: its footprint covers the point")
                continue
            near = min((math.dist(pos(u), pos(p)) for u in by_step.get((int(s['leg']), int(s['seq'])), [])
                        if abs(float(u['z']) - float(p['z'])) <= dz), default=999.0)
            if near <= 25.0:
                problems.append(f"{where}: a unit stands {near:.1f} yd from it")
    return problems


def test_cathedral_clears_its_way_in(shipped_files, work):
    """The shipped Cathedral plan clears the packs its leg-0 route passes (cathedral_route_problems), each one by its own
    pull row before the first walk point that has it in reach (same stand, radius and entries as the leg-1 row it came from,
    its unit rows moved with it, the leg-1 row gone); the exporter without the fix leaves the problem (the check bites), and the fix runs once."""
    path = shipped_files.get('scarlet_cathedral')
    if not path:
        return ['scarlet_cathedral: no shipped file']
    problems = [f'scarlet_cathedral: {p}' for p in cathedral_route_problems(path[0])]
    T = read_plan(path[0])
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T.get('ai_dungeon_step_unit', (None, []))[1]
    leg0 = sorted((s for k, s in steps.items() if k[0] == 0), key=lambda s: int(s['seq']))
    pulls = [s for s in leg0 if str(s['comment']).startswith('cleared on the way in: leg 1 ')]
    if len(pulls) != 17:
        problems.append(f'scarlet_cathedral: {len(pulls)} packs are cleared on the way in, not 17')
    for s in pulls:
        i = leg0.index(s)
        nxt = next((t for t in leg0[i:] if t['kind'] == 'move'), None)
        mine = [u for u in units if (int(u['leg']), int(u['seq'])) == (0, int(s['seq']))]
        if nxt is None or not mine:
            problems.append(f"scarlet_cathedral: {s['comment']} has no walk point after it or no unit rows")
    hold = [s for k, s in steps.items() if k[0] == 1 and s['kind'] == 'hold']
    if not hold or hold[0]['entries'] != '3976,3977':
        problems.append('scarlet_cathedral: the leg-1 event hold changed')

    # The same export without the fix has the problem the check names, so the check is not vacuous.
    source, src_text = FROM_STEPS['scarlet_cathedral']
    out = os.path.join(work, 'cathedral_nofix.sql')
    saved_fixes, saved_argv = dict(P.FROM_STEPS_FIXES), sys.argv
    P.FROM_STEPS_FIXES.clear()
    stderr, sys.stderr = sys.stderr, open(os.devnull, 'w')
    try:
        sys.argv = ['plan_rows_forever.py', '--from-steps', '--plan', 'scarlet_cathedral', '--sql', os.path.join(REPO, source),
                    '--source', src_text, '--out', out]
        P.main()
    finally:
        sys.stderr.close()
        sys.stderr = stderr
        sys.argv = saved_argv
        P.FROM_STEPS_FIXES.update(saved_fixes)
    before = cathedral_route_problems(out)
    if len(before) < 17:
        problems.append(f'scarlet_cathedral: the unfixed export has only {len(before)} route problems (the check is blind)')

    # The fix is idempotent.
    T2 = read_plan(path[0])
    st = [dict(s) for s in T2['ai_dungeon_step'][1]]
    un = [dict(u) for u in T2.get('ai_dungeon_step_unit', (None, []))[1]]
    key = lambda rows, c: sorted(tuple(str(r[k]) for k in c) for r in rows)
    scols, ucols = ('leg', 'seq', 'kind', 'x', 'y', 'comment', 'entries'), ('leg', 'seq', 'idx', 'entry', 'x', 'y')
    a, b, log = key(st, scols), key(un, ucols), []
    P.fix_scarlet_cathedral(st, un, log)
    if key(st, scols) != a or key(un, ucols) != b or not any('already pulls' in l for l in log):
        problems.append('scarlet_cathedral: the fix runs twice and changes the plan again')
    return problems


def test_blackfathom_entry_walk(shipped_files, work):
    """The BFD plan starts at the instance entrance and walks in.

    The exported plan opened on the pool's floor 203 yd from the entrance, so a start at the entrance was refused
    (AiPlayerbot.ReactDistance) and a live run had to be teleported onto the pool. The per-plan fix writes the world's
    mesh route (every hop a complete `path-check` on map 48) as leg-0 move rows, ending on the surface above the pool
    point; the plan's own move to the pool point then follows.
    """
    problems = []
    path = shipped_files.get('blackfathom_deeps')
    if not path:
        return ['blackfathom_deeps: no shipped file']
    new = read_plan(path[0])
    previous = os.path.join(ROOT, 'sql', 'world', '2026_11_23_11_tortoisebots_plan_blackfathom_deeps.sql')
    if not os.path.exists(previous):
        return ['blackfathom_deeps: the previous migration is gone (the fix needs it as its input)']
    old = read_plan(previous)
    steps = [dict(s) for s in old['ai_dungeon_step'][1]]
    units = [dict(u) for u in old.get('ai_dungeon_step_unit', (None, []))[1]]
    log = []
    P.fix_blackfathom_deeps(steps, units, log)
    if not any('26 entry walk moves' in l for l in log):
        problems.append(f'blackfathom_deeps: the fix did not run: {log}')
    key = lambda r: (int(r['leg']), int(r['seq']), r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3),
                     round(float(r['z']), 3), str(r['comment']))
    got = sorted(key(r) for r in steps)
    want = sorted(key(r) for r in new['ai_dungeon_step'][1])
    if got != want:
        problems.append('blackfathom_deeps: the shipped steps are not the fix applied to the previous migration')
    ukey = lambda r: (int(r['leg']), int(r['seq']), int(r['idx']), int(r['entry']), round(float(r['x']), 3),
                      round(float(r['y']), 3), round(float(r['z']), 3), r['role'])
    if sorted(ukey(u) for u in units) != sorted(ukey(u) for u in new.get('ai_dungeon_step_unit', (None, []))[1]):
        problems.append('blackfathom_deeps: the unit rows of the fix differ from the shipped ones')

    leg0 = sorted((s for s in new['ai_dungeon_step'][1] if int(s['leg']) == 0), key=lambda s: int(s['seq']))
    first = leg0[0]
    if not (first['kind'] == 'move' and abs(float(first['x']) + 150.234) < 0.01 and abs(float(first['y']) - 106.594) < 0.01):
        problems.append(f'blackfathom_deeps: leg 0 seq 0 is not the instance entrance: {first}')
    pool = next((i for i, s in enumerate(leg0) if s['kind'] == 'move' and abs(float(s['x']) + 323.85) < 0.01
                 and abs(float(s['y']) - 193.84) < 0.01 and abs(float(s['z']) + 64.68) < 0.01), None)
    if pool is None:
        return problems + ['blackfathom_deeps: the pool point move is gone']
    entry = leg0[:pool]
    walk = [s for s in entry if s['kind'] == 'move']
    if any(s['kind'] not in ('move', 'pull') for s in entry):
        problems.append('blackfathom_deeps: the entry walk carries a row that is neither a move nor a pack pull')
    if not (abs(float(entry[-1]['x']) - float(leg0[pool]['x'])) < 0.01 and abs(float(entry[-1]['y']) - float(leg0[pool]['y'])) < 0.01
            and abs(float(entry[-1]['z']) - float(leg0[pool]['z'])) > 5.0):
        problems.append('blackfathom_deeps: the entry walk does not end on the surface above the pool point')
    hops = [math.dist((float(a['x']), float(a['y']), float(a['z'])), (float(b['x']), float(b['y']), float(b['z'])))
            for a, b in zip(walk, walk[1:])]
    if not hops or max(hops) > 32.0:
        problems.append(f'blackfathom_deeps: an entry hop is {max(hops or [0.0]):.1f} yd (the mesh route is at most 31)')

    # Every pack that stands within the check's near radius (15 yd) of a walk point is pulled on the way in: its own
    # pull row (same stand, radius and entries) sits before the nearest walk point, its unit rows are on that row, and
    # the leg it came from keeps its row without unit rows (it finds them gone). The packs come from the fix's own
    # input (the previous migration, which still has every unit row), so the rule is checked against the data it read.
    shipped_steps = new['ai_dungeon_step'][1]
    shipped_units = new.get('ai_dungeon_step_unit', (None, []))[1]
    by_step = {}
    for u in shipped_units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    old_units = {}
    for u in old.get('ai_dungeon_step_unit', (None, []))[1]:
        old_units.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    walk_pts = [(float(s['x']), float(s['y']), float(s['z'])) for s in walk]
    entry_pulls = [s for s in entry if s['kind'] == 'pull']
    expected = 0
    for s in old['ai_dungeon_step'][1]:
        leg, seq = int(s['leg']), int(s['seq'])
        if s['kind'] != 'pull' or leg == 0 or (leg, seq) not in old_units:
            continue
        us = old_units[(leg, seq)]
        near = min(math.dist((float(u['x']), float(u['y']), float(u['z'])), p) for u in us for p in walk_pts)
        if near > 15.0:
            continue
        expected += 1
        row = next((p for p in entry_pulls if str(p['comment']) == f"cleared on the way in: leg {leg} {s['comment']}"), None)
        if row is None:
            problems.append(f"blackfathom_deeps: the pack of leg {leg} {s['comment']} ({s['entries']}, {near:.1f} yd off "
                            f"the walk) is not pulled on the way in")
            continue
        if (round(float(row['x']), 3), round(float(row['y']), 3), round(float(row['z']), 3),
                float(row['radius']), str(row['entries'])) != (round(float(s['x']), 3), round(float(s['y']), 3),
                                                               round(float(s['z']), 3), float(s['radius']), str(s['entries'])):
            problems.append(f"blackfathom_deeps: the entry-walk pull of leg {leg} {s['comment']} is not the pack's own row")
        moved = by_step.get((0, int(row['seq'])), [])
        if sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in moved) != \
                sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in us):
            problems.append(f"blackfathom_deeps: the unit rows of leg {leg} {s['comment']} did not move with its entry-walk pull")
        if by_step.get((leg, seq)):
            problems.append(f"blackfathom_deeps: leg {leg} {s['comment']} kept its unit rows")
    if expected != len(entry_pulls):
        problems.append(f'blackfathom_deeps: {len(entry_pulls)} entry-walk pulls for {expected} packs near the walk')

    # The fix is idempotent: a plan that already carries the walk is left alone.
    steps2 = [dict(s) for s in new['ai_dungeon_step'][1]]
    units2 = [dict(u) for u in new.get('ai_dungeon_step_unit', (None, []))[1]]
    before_steps, before_units = sorted(key(r) for r in steps2), sorted(ukey(u) for u in units2)
    log2 = []
    P.fix_blackfathom_deeps(steps2, units2, log2)
    if sorted(key(r) for r in steps2) != before_steps or sorted(ukey(u) for u in units2) != before_units:
        problems.append('blackfathom_deeps: the fix runs twice and duplicates the walk')
    if not any('already in the plan' in l for l in log2):
        problems.append(f'blackfathom_deeps: the second run is silent: {log2}')
    return problems


def test_zulfarrak_trigger_is_armed_by_the_shipped_migrations():
    """The shipped Zul'Farrak plan's walk-in move names trigger 962 after every migration.

    The generated plan writes the move with entry 0 (the Turtle route's hand-set UPDATE is not an
    INSERT, so --from-steps cannot carry it), and AiPlayerbot.BotAreaTriggers defaults to empty. A
    later migration must arm 962, or an all-bot run never starts at_zumrah."""
    files = sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_*.sql')))
    inserting = None
    rows = {}
    for path in files:
        text = open(path, encoding='utf-8').read()
        if re.search(r"INSERT INTO `ai_dungeon_step`.*?\('zulfarrak',", text, re.S):
            table = P.parse_sql(text)
            if 'ai_dungeon_plan' not in table:
                continue    # a later fix of single legs (TBF #928) is no plan insert
            inserting = path
            rows = {(int(s['leg']), int(s['seq'])): dict(s)
                    for s in table['ai_dungeon_step'][1] if s['plan'] == 'zulfarrak'}
    if inserting is None or not rows:
        return 'no migration inserts the zulfarrak steps'
    leg, seq = 11, 101
    row = rows.get((leg, seq))
    if row is None:
        return f'zulfarrak: no step at leg {leg} seq {seq}'
    if row['kind'] != 'move':
        return f'zulfarrak: leg {leg} seq {seq} is {row["kind"]}, not move'
    applied = None
    for path in files:
        if path <= inserting:
            continue
        text = open(path, encoding='utf-8').read()
        for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `entry` = (\d+)(.*?)WHERE ([^;]*);", text, re.S):
            where = m.group(3)
            if not (re.search(r"`plan` = 'zulfarrak'", where) and re.search(r"`leg` = %d" % leg, where) and
                    re.search(r"`seq` = %d" % seq, where)):
                continue
            row['entry'] = m.group(1)
            comment = re.search(r"`comment` = '((?:[^']|'')*)'", m.group(2))
            if comment:
                row['comment'] = comment.group(1).replace("''", "'")
            applied = path
    if row['entry'] != '962':
        return f'zulfarrak: leg {leg} seq {seq} entry is {row["entry"]}, not 962'
    if 'needs AiPlayerbot.BotAreaTriggers' in row['comment']:
        return f'zulfarrak: leg {leg} seq {seq} still asks for the allowlist'
    if applied is None:
        return 'no migration after the insert arms 962'
    # A later re-insert would write entry 0 over it.
    for path in files:
        if path <= applied:
            continue
        later = open(path, encoding='utf-8').read()
        if not re.search(r"INSERT INTO `ai_dungeon_step`.*?\('zulfarrak',", later, re.S):
            continue
        if any(s['plan'] == 'zulfarrak' and (int(s['leg']), int(s['seq'])) == (leg, seq)
               for s in P.parse_sql(later).get('ai_dungeon_step', (None, []))[1]):
            return f'{os.path.basename(path)} re-inserts the zulfarrak steps after the trigger update'
    return ''


MARAUDON_SLUDGE_FIX = '2026_12_06_02_tortoisebots_plan_maraudon_orange_sludge_fix.sql'
MARAUDON_PLAN = '2026_12_03_98_tortoisebots_plan_maraudon_orange.sql'


# The pool between the west bypass and group 12 (live run 3 of PR #935, 2026-12-07): the lead's liquid scans found a floor 3.3-3.8
# yd under the water level -50.2 over x 902-923, y -288 to -316 (killed a priest at 917.3 -308.4 -52.6) and refused the move
# "crosses or ends in liquid". POOL_POINT is where the priest died; no leg-0 move between the last bypass point before the pool
# and pull group 12 stands within POOL_RADIUS of it (11 yd: the deep floor of the pool's south lobe reaches 8-10 yd from it, its
# northern lobe 21 yd; the rim cells below cover what the point does not), and none within RIM_CLEAR of a wet floor cell that
# the scans of that run reported at the rim (x, y, floor z; all under the water level -50.2). A straight hop may touch a rim cell
# no deeper than POOL_WADE_MAX (the south tip at 908.9 -319.1 is 0.2 yd deep) but never pass within a yard of a deeper one.
POOL_POINT = (917.3, -308.4)
POOL_RADIUS = 11.0
POOL_RIM_CLEAR = 3.5
POOL_WATER_LEVEL = -50.2
POOL_WADE_MAX = 1.5  # a hop through water this shallow is waded by the run (live run 3 waded 1.5 yd); deeper is refused
POOL_RIM_WET = [(906.5, -300.6, -53.6), (905.5, -300.9, -53.5), (907.1, -298.8, -52.3), (906.9, -298.7, -51.6),
                (902.9, -302.7, -50.8), (902.3, -303.5, -50.7), (902.9, -313.1, -52.1), (902.5, -309.9, -53.7),
                (901.7, -308.7, -53.4), (901.4, -308.0, -53.1), (905.9, -316.1, -51.5), (907.4, -317.0, -51.6),
                (908.9, -319.1, -50.4), (910.4, -317.0, -51.7), (911.9, -316.1, -51.7), (915.3, -314.3, -53.5)]


# Three Constrictor Vines 12220 (rooted) in no pull row of the plan, 7.5-8.3 yd from the west bypass point 895.5 -277.3: live run 3
# (PR #935) walked onto them and fought them mid-move with the Celebrian Dryad 11793 whose lap passes them. They get a pull of their
# own after the bypass point 918 -256, before the walk goes on past them.
WEST_VINES_COMMENT = 'pull vines west'
WEST_VINES = [(887.305, -278.695, -45.845), (889.728, -282.184, -45.845), (888.269, -275.058, -45.714)]
WEST_VINES_WAKE = 22.0  # 20 yd plus the levels a level-48 creature stands above a level-46 party
# The Celebrian Dryad 11793 that joined the west vines fight in live run 5 (2 x 11793 + 2 x 12220): group 13's patroller (spawn guid
# 20054129, path 800541290, lap through 894.6 -281.2 and 893.1 -281.4, 5-7 yd from the vines). It is a 'patrol' unit row of the vines
# step, not of group 13's.
WEST_DRYAD = (906.332, -335.134, -49.578)
WEST_DRYAD_PATH = '800541290'
WEST_DRYAD_REACH = 8.0  # the lap's waypoints pass this close to a vine
# Group 14 (three 12220 vines, 16-21.5 yd from the group 12 stand) and group 12 (23.2 yd from the nearest vine): live run 5 pulled
# group 12 from the stand 913.1 -319.8 and group 14 woke with it (nearest member 10.6 yd from the vines). No stand keeps group
# 12's pull clear of them, so group 14 is pulled first, from the same stand, and the stand is repeated before group 12.
GROUP12_STAND = (913.1, -319.8, -48.3)
# Live run 6 (PR #935 at 86e02e356): group 14 pulled from that stand, 15.5 yd from group 12, and a 12219 of group 12 joined the fight.
# Group 14 is pulled from the dry bypass point of the step before it instead (the navmesh floor there is -48.93, 24.7 yd from group 12,
# 25.0 / 25.3 / 20.9 yd from the vines; every hop to and from it is a complete map 349 navmesh walk with no water polygon).
# Live run 7 (PR #935 at 4ac4c5415): from there the tank walked 21 yd to 910.4 -328.9 and 912.0 -330.8, the party stayed 10-15 yd
# behind and then spread round the vines' south side (898-910 -342 to -350, one to 932.7 -347.4), where a Vile Larva pack of group 15
# woke (its nearest larva is 23.1 yd from the vine at 915.16 -341.19) and killed the rogue; the fight ended in the pool. The stand is
# now on the tank's own walked line (between 902.9 -319.1 and 910.4 -328.9, both cells the run stood on, dry at z -49.3 and -48.5),
# so the party gathers 10.9 yd from the nearest vine and the pull is the short walk in, not a 21 yd one.
GROUP14_STAND = (909.0, -327.0, -48.6)
GROUP14_STAND_CLEAR_YD = 22.0   # 20 yd plus the levels a level-48 creature stands above a level-46 party: group 12 must not wake
GROUP14_STAND_REACH_YD = 12.0   # the stand is this close or closer to the nearest vine (the tank's walk in is short)
GROUP14_ENGAGE_YD = 7.0         # the tank pulls from this far from the nearest vine (live run 7: 6.1 and 8.5 yd)
# Vile Larvae 12218 (group 15, pulled at seq 29 AFTER the vines: no way reaches them without passing the vines) and the 13533
# patroller: every spawn of them within LARVA_OWNED_YD of the vines is a unit row of exactly one step; those within LARVA_JOIN_YD of
# a vine are 'patrol' unit rows of the vines step and leave group 15's row (they join its fight when a party member stands within
# their 22 yd wake ring: live run 7; a spawn named by two steps binds only one row, like the dryad patroller before). The stand and the engage point stay LARVA_CLEAR_YD or more from every one of them.
LARVA_ENTRIES = (12218, 13533)
LARVA_OWNED_YD = 60.0
LARVA_JOIN_YD = 30.0
LARVA_CLEAR_YD = 22.0
# The Celebrian Dryads 11793 of group 13 are one formation (creature_formations: leader 20054129 = the patroller, member 20054128 =
# the idle dryad at 1.955 yd, angle 90, group AI 515, read on the test server's world DB): the idle one walks with the patroller,
# so both join the west vines fight (live runs 5 and 6: 2 x 11793 + 2 x 12220).
WEST_DRYAD_FOLLOWER = (904.478, -335.754, -49.76)
WEST_DRYAD_SPAWN_YD = 60.0  # every 11793 spawn this close to the west vines pull centre must be owned by a unit row


def _maraudon_west_vines_errors(new_steps, by_new, skip_pos):
    """The west vines pull: one row, entries 12220, its radius holds the three vines and no other step's unit, every leg-0 move
    before it is WEST_VINES_WAKE yd or more from each vine (they wake for the pull, not on the walk), it comes right after a move,
    and it is 25 yd or more from every skipped sludge."""
    errors = []
    found = [q for q, s in new_steps.items() if s['kind'] == 'pull' and str(s['comment']) == WEST_VINES_COMMENT]
    if len(found) != 1:
        return [f'{len(found)} west vines pull rows, not one']
    q = found[0]
    s = new_steps[q]
    p = (float(s['x']), float(s['y']), float(s['z']))
    if str(s['entries']) != '12220' or int(s['flags']) != 0:
        errors.append(f'the west vines pull has entries {s["entries"]} flags {s["flags"]} (want 12220, 0)')
    for v in WEST_VINES:
        if math.dist(p, v) > float(s['radius']):
            errors.append(f'the west vine at {v} is outside the pull radius')
    for other, us in by_new.items():
        if other != q:
            for u in us:
                if u['role'] != 'patrol' and math.dist(p, (float(u['x']), float(u['y']), float(u['z']))) <= float(s['radius']):
                    errors.append(f'a unit of seq {other} stands inside the west vines pull radius')
    if new_steps.get(q - 1, {}).get('kind') != 'move':
        errors.append('the west vines pull does not follow a move')
    for k in range(q):
        m = new_steps[k]
        if m['kind'] in ('move', 'move_direct', 'move_hop_exact'):
            near = min(math.dist((float(m['x']), float(m['y']), float(m['z'])), v) for v in WEST_VINES)
            if near < WEST_VINES_WAKE:
                errors.append(f'leg 0 seq {k} ({m["comment"]}) before the west vines pull is {near:.1f} yd from a vine')
    if min(math.dist(p, sp) for sp in skip_pos) < 25.0:
        errors.append('the west vines pull is within 25 yd of a skipped sludge')
    return errors


def _maraudon_group14_errors(new_steps, by_new):
    """Group 14 (three 12220 vines) is pulled before group 12, each from a 'pull stand' at GROUP12_STAND, with the stand row
    right before each pull; group 13 is pulled after group 12 and no longer names the dryad patroller; the dryad's lap passes
    WEST_DRYAD_REACH yd or less from a west vine (the data the patrol row stands on)."""
    errors = []
    q = {}
    pos3 = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    for name in ('pull group 14', 'pull group 12', 'pull group 13', WEST_VINES_COMMENT):
        found = [k for k, s in new_steps.items() if str(s['comment']) == name]
        if len(found) != 1:
            return [f'{len(found)} rows named {name}, not one']
        q[name] = found[0]
    if not q[WEST_VINES_COMMENT] < q['pull group 14'] < q['pull group 12'] < q['pull group 13']:
        errors.append('the pulls are not in the order west vines, group 14, group 12, group 13 (group 12\'s pull must not '
                      'wake group 14: live run 5)')
    for name, want in (('pull group 14', GROUP14_STAND), ('pull group 12', GROUP12_STAND)):
        stand = new_steps.get(q[name] - 1, {})
        if stand.get('kind') != 'move' or str(stand.get('comment')) != 'pull stand' or math.dist(pos3(stand), want) > 0.05:
            errors.append(f'{name} has no pull stand at {want[:2]} right before it')
    if q['pull group 12'] != q['pull group 14'] + 2:
        errors.append('the stand is not repeated between pull group 14 and pull group 12')
    # Group 14's stand keeps group 12 asleep (live run 6: from 913.1 -319.8, 15.5 yd away, a 12219 joined), stays in reach of the
    # vines, is dry (above the pool's water level, clear of every wet rim cell) and so is the straight walk to the vines' pack.
    stand14 = new_steps.get(q['pull group 14'] - 1, {})
    if stand14:
        g12 = [pos3(u) for u in by_new.get(q['pull group 12'], [])]
        g14 = [pos3(u) for u in by_new.get(q['pull group 14'], []) if u['role'] == 'pack']
        s14 = pos3(stand14)
        if not g12 or len(g14) != 3:
            errors.append('pull group 12 has no unit rows or pull group 14 is not three vines')
        else:
            near12 = min(math.dist(s14, p) for p in g12)
            if near12 < GROUP14_STAND_CLEAR_YD:
                errors.append(f'the pull stand before pull group 14 is {near12:.1f} yd from a group 12 unit '
                              f'(want {GROUP14_STAND_CLEAR_YD:.0f} or more: live run 6, a 12219 joined from 15.5 yd)')
            vine = min(math.dist(s14, p) for p in g14)
            if vine > GROUP14_STAND_REACH_YD:
                errors.append(f'the pull stand before pull group 14 is {vine:.1f} yd from the nearest vine '
                              f'(want {GROUP14_STAND_REACH_YD:.0f} or less: a long walk in leaves the party behind, live run 7)')
            # The walk to the vine nearest the stand (the first target of a pull from there; the eastern vine 921.98 -335.18 is itself
            # 23.2 yd from group 12, so a melee fight on its north side is inside the ring from any stand: live run 7 decides).
            target = min(g14, key=lambda p: math.dist(s14, p))
            walk = min(math.dist(tuple(s14[k] + (target[k] - s14[k]) * i / 100 for k in range(3)), p)
                       for i in range(101) for p in g12)
            if walk < GROUP14_STAND_CLEAR_YD:
                errors.append(f'the straight walk from the stand to the nearest vine passes {walk:.1f} yd from a group 12 unit '
                              f'(want {GROUP14_STAND_CLEAR_YD:.0f} or more)')
            # The engage point: where the tank stops to pull, GROUP14_ENGAGE_YD short of the nearest vine on that walk. It keeps
            # group 12 asleep and is dry (live run 7: the fight ended in the pool).
            span = math.dist(s14, target)
            engage = tuple(target[k] + (s14[k] - target[k]) * min(1.0, GROUP14_ENGAGE_YD / span) for k in range(3))
            e12 = min(math.dist(engage, p) for p in g12)
            if e12 < GROUP14_STAND_CLEAR_YD:
                errors.append(f'the engage point {engage[0]:.1f} {engage[1]:.1f} is {e12:.1f} yd from a group 12 unit '
                              f'(want {GROUP14_STAND_CLEAR_YD:.0f} or more)')
            if engage[2] <= POOL_WATER_LEVEL:
                errors.append(f'the engage point is at z {engage[2]:.1f}, not above the water level {POOL_WATER_LEVEL}')
            for wx, wy, _ in POOL_RIM_WET:
                if math.dist(engage[:2], (wx, wy)) < POOL_RIM_CLEAR:
                    errors.append(f'the engage point is {math.dist(engage[:2], (wx, wy)):.1f} yd from a wet cell {wx} {wy}')
        if s14[2] <= POOL_WATER_LEVEL:
            errors.append(f'the pull stand before pull group 14 is at z {s14[2]}, not above the water level {POOL_WATER_LEVEL}')
        for wx, wy, _ in POOL_RIM_WET:
            if math.dist(s14[:2], (wx, wy)) < POOL_RIM_CLEAR:
                errors.append(f'the pull stand before pull group 14 is {math.dist(s14[:2], (wx, wy)):.1f} yd from a wet cell {wx} {wy}')
    # Every 11793 spawn within WEST_DRYAD_SPAWN_YD of the west vines pull is owned: the patroller (a patrol row of that step) and
    # its formation follower (group 13's pack row), so neither is a surprise add at step 16.
    spawns, _ = P.read_spawns(349)
    vines = new_steps[q[WEST_VINES_COMMENT]]
    owned = {}
    for k, us in by_new.items():
        for u in us:
            owned.setdefault((round(float(u['x']), 3), round(float(u['y']), 3)), set()).add(k)
    for sp in spawns:
        if int(sp['entry']) == 11793 and math.dist((float(sp['x']), float(sp['y']), float(sp['z'])), pos3(vines)) <= WEST_DRYAD_SPAWN_YD:
            seqs = owned.get((round(float(sp['x']), 3), round(float(sp['y']), 3)), set())
            want = q[WEST_VINES_COMMENT] if abs(float(sp['x']) - WEST_DRYAD[0]) < 0.01 else q['pull group 13']
            if want not in seqs:
                errors.append(f'the 11793 spawn {sp["guid"]} at {sp["x"]} {sp["y"]} is not a unit row of seq {want}')
    follower = [sp for sp in spawns if int(sp['entry']) == 11793 and
                abs(float(sp['x']) - WEST_DRYAD_FOLLOWER[0]) < 0.01 and abs(float(sp['y']) - WEST_DRYAD_FOLLOWER[1]) < 0.01]
    if len(follower) != 1 or math.dist(WEST_DRYAD[:2], WEST_DRYAD_FOLLOWER[:2]) > 2.5:
        errors.append('the patroller\'s formation follower is no longer a spawn within 2.5 yd of it')
    if sorted(int(u['entry']) for u in by_new.get(q['pull group 13'], [])) != [11793]:
        errors.append('pull group 13 is not the one idle dryad (the patroller is a west vines unit row)')
    path = os.path.join(ROOT, 'data', 'plans', 'paths-map349.tsv')
    nodes = [(float(c[2]), float(c[3])) for c in (ln.split('\t') for ln in open(path, encoding='utf-8') if not ln.startswith('#'))
             if len(c) >= 5 and c[0] == WEST_DRYAD_PATH]
    if not nodes or min(math.dist(n, v[:2]) for n in nodes for v in WEST_VINES) > WEST_DRYAD_REACH:
        errors.append(f'path {WEST_DRYAD_PATH} no longer passes within {WEST_DRYAD_REACH} yd of a west vine')
    return errors


def _maraudon_larva_errors(new_steps, by_new):
    """The Vile Larvae 12218 and the 13533 patroller near group 14's vines (live run 7: a larva of group 15 joined the vines fight
    and killed the rogue). Every spawn of them within LARVA_OWNED_YD of a vine is a unit row of the plan; those within
    LARVA_JOIN_YD of a vine are also 'patrol' rows of the vines step (they may join its fight, they never hold the row); and the
    stand and the engage point of the vines pull stay LARVA_CLEAR_YD or more from every one of them."""
    errors = []
    pos3 = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    q14 = [k for k, st in new_steps.items() if str(st['comment']) == 'pull group 14']
    if len(q14) != 1:
        return ['no single pull group 14 row for the larva check']
    q14 = q14[0]
    vines = [pos3(u) for u in by_new.get(q14, []) if u['role'] == 'pack']
    if len(vines) != 3:
        return ['pull group 14 is not three vines (larva check)']
    # The vines step's engaged list names the larvae and the patroller too: a larva that joins the fight is then in the step's entries.
    engaged = {int(x) for x in str(new_steps[q14]['entries']).split(',') if x.strip()}
    for e in LARVA_ENTRIES:
        if e not in engaged:
            errors.append(f'the vines step (seq {q14}) has entries {new_steps[q14]["entries"]}, no {e} (a joining {e} is not engaged)')
    spawns, _ = P.read_spawns(349)
    larvae = [sp for sp in spawns if int(sp['entry']) in LARVA_ENTRIES and
              min(math.dist((sp['x'], sp['y'], sp['z']), v) for v in vines) <= LARVA_OWNED_YD]
    if not [sp for sp in larvae if int(sp['entry']) == 12218]:
        errors.append(f'no Vile Larva 12218 spawn within {LARVA_OWNED_YD:.0f} yd of the vines (the data this test reads moved)')
    owned = {}
    for k, us in by_new.items():
        for u in us:
            owned.setdefault((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)), []).append((k, u['role']))
    for sp in larvae:
        key = (int(sp['entry']), round(sp['x'], 3), round(sp['y'], 3))
        near = min(math.dist((sp['x'], sp['y'], sp['z']), v) for v in vines)
        rows = owned.get(key, [])
        if len(rows) > 1:
            # MatchPlanUnits binds one row to one spawn and gives a spawn to a pack row before any patrol row: a spawn named by two
            # steps leaves the patrol row unbound (the dryad patroller left group 13's row for the same reason).
            errors.append(f'the {sp["entry"]} spawn {sp["guid"]} at {sp["x"]} {sp["y"]} is a unit row of {len(rows)} steps '
                          f'{sorted(k for k, _ in rows)} (one row binds one spawn)')
        if not rows:
            errors.append(f'the {sp["entry"]} spawn {sp["guid"]} at {sp["x"]} {sp["y"]} ({near:.1f} yd from a vine) is no unit row of the plan')
        elif near <= LARVA_JOIN_YD and (q14, 'patrol') not in rows:
            errors.append(f'the {sp["entry"]} spawn {sp["guid"]} at {sp["x"]} {sp["y"]} is {near:.1f} yd from a vine '
                          f'(within {LARVA_JOIN_YD:.0f}) and no patrol row of the vines step (seq {q14})')
    stand = new_steps.get(q14 - 1)
    if stand and stand['kind'] == 'move':
        s14 = pos3(stand)
        target = min(vines, key=lambda p: math.dist(s14, p))
        span = math.dist(s14, target)
        engage = tuple(target[k] + (s14[k] - target[k]) * min(1.0, GROUP14_ENGAGE_YD / span) for k in range(3))
        for label, pt in (('stand', s14), ('engage point', engage)):
            for sp in larvae:
                d = math.dist(pt, (sp['x'], sp['y'], sp['z']))
                if d < LARVA_CLEAR_YD:
                    errors.append(f'the {label} {pt[0]:.1f} {pt[1]:.1f} is {d:.1f} yd from the {sp["entry"]} spawn {sp["guid"]} '
                                  f'(want {LARVA_CLEAR_YD:.0f} or more)')
    return errors


def _maraudon_pool_errors(new_steps, group11_seq):
    """No move from the first bypass point after group 11 to pull group 12 ends in or crosses the pool: each is POOL_RADIUS yd
    or more from POOL_POINT and POOL_RIM_CLEAR or more from every probed wet rim cell, and no hop between them passes closer
    (sampled every yd)."""
    errors = []
    pull12 = [q for q, s in new_steps.items() if str(s['comment']) == 'pull group 12']
    if len(pull12) != 1:
        return ['no single pull group 12 row for the pool check']
    pts = [(q, (float(new_steps[q]['x']), float(new_steps[q]['y']))) for q in range(group11_seq + 1, pull12[0])
           if new_steps[q]['kind'] == 'move']
    pts = [(q, p) for q, p in pts if q >= 15]
    if not any(q >= 17 for q, _ in pts):
        errors.append('no move between the bypass and pull group 12 for the pool check')
    prev = None
    for q, p in pts:
        near = math.dist(p, POOL_POINT)
        if near < POOL_RADIUS:
            errors.append(f'leg 0 seq {q} is {near:.1f} yd from the pool point {POOL_POINT} (want {POOL_RADIUS} or more)')
        for wx, wy, _ in POOL_RIM_WET:
            if math.dist(p, (wx, wy)) < POOL_RIM_CLEAR:
                errors.append(f'leg 0 seq {q} is {math.dist(p, (wx, wy)):.1f} yd from a wet pool cell at {wx} {wy}')
        if prev is not None:
            n = max(1, math.ceil(math.dist(prev, p)))
            for i in range(n + 1):
                s = tuple(prev[k] + (p[k] - prev[k]) * i / n for k in range(2))
                if math.dist(s, POOL_POINT) < POOL_RADIUS - 6.0 or \
                        any(math.dist(s, (wx, wy)) < 1.0 for wx, wy, wz in POOL_RIM_WET if POOL_WATER_LEVEL - wz > POOL_WADE_MAX):
                    errors.append(f'the hop into leg 0 seq {q} passes through the pool at {s[0]:.1f} {s[1]:.1f}')
                    break
        prev = p
    return errors


def test_maraudon_orange_sludge_fix():
    """Issue #929: the Creeping Sludge 12222 packs of Maraudon (orange) leg 0.

    The 2026-12-06 level-46 runs wiped at pull groups 6 and 7 (group 7's five sludges wake group 8's two 16-18 yd away, inside
    the 20 yd call-for-help ring: seven elites in one fight, from any stand; groups 9 and 10 stand 19.5 yd apart and wake as
    one more pack of seven). The rows-only migration replaces leg 0's rows: pull groups 6 and 11 each get a stand move right
    before them, 19-25 yd from their nearest sludge and over 30 yd from every unit still alive, and pull groups 7, 8, 9 and 10
    are NOT fought: their pull, stand and unit rows are gone (106 - 14 = 92 unit rows) and the walk goes round them on four
    seven bypass moves (the first three stay 25 yd or more from each of their fourteen sludges, the navmesh's one neck is 23 yd from
    group 10 and no path keeps 25 there: the migration's header says so; the last four go round the pool on the way to group 12, see
    POOL_POINT) and a dry pull stand before group 12; every kept row of every leg is 25 yd or more from them in 3D;
    each pull's radius holds its own units and no other step's; the unit rows are the old ones; no leg-0 move-to-move hop is
    over 60 yd; the plan row (kill_first) stays; the migration replays twice over the old rows with the same result.
    Live run 3 walked onto three Constrictor Vines 12220 that no pull row named, 7.5 yd from the west bypass point 895.5 -277.3:
    they are a pull of their own (WEST_VINES) after the second bypass point, 22 yd or more from every move before it, and the
    dryad patroller that joined them is a 'patrol' unit row of that step (WEST_DRYAD), no longer group 13's.
    Live run 5 woke group 14 (three 12220 vines 16-21.5 yd from the group 12 stand) with the group 12 pull: group 14 is now pulled
    first from the same stand, the stand is repeated before group 12 (_maraudon_group14_errors)."""
    import sqlite3
    path = os.path.join(ROOT, 'sql', 'world', MARAUDON_SLUDGE_FIX)
    old_path = os.path.join(ROOT, 'sql', 'world', MARAUDON_PLAN)
    if not os.path.exists(path):
        return [f'{MARAUDON_SLUDGE_FIX} is gone']
    errors = []
    text = open(path, encoding='utf-8').read()
    code = re.sub(r'^--.*$', '', text, flags=re.M)
    T = read_plan(path)
    O = read_plan(old_path)
    if 'ai_dungeon_plan' in T or re.search(r"(UPDATE|INSERT INTO|DELETE FROM) `ai_dungeon_(plan|leg|boss|leg_need)`", code):
        errors.append('the migration touches the plan, leg, leg_need or boss rows (rows of leg 0 only)')
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_orange'} or \
            set(re.findall(r"^\('(\w+)', \d+, \d+,", code, re.M)) != {'maraudon_orange'}:
        errors.append('the migration names another plan than maraudon_orange')
    if "'12217,12219,12222'" not in open(old_path, encoding='utf-8').read():
        errors.append('the plan row no longer lists 12222 in kill_first (the migration leaves it)')
    new_steps = {int(s['seq']): s for s in T['ai_dungeon_step'][1]}
    new_units = T['ai_dungeon_step_unit'][1]
    if any(int(s['leg']) != 0 for s in T['ai_dungeon_step'][1]) or any(int(u['leg']) != 0 for u in new_units):
        errors.append('a migration row is not leg 0')
    if sorted(new_steps) != list(range(len(new_steps))):
        errors.append(f'leg 0 seqs are not 0..{len(new_steps) - 1}')
    pulls = sum(1 for s in new_steps.values() if s['kind'] == 'pull')
    head = re.search(r'^-- maraudon_orange leg 0: (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if not head or tuple(int(g) for g in head.groups()) != (len(new_steps), pulls, len(new_units)):
        errors.append(f'header {head.groups() if head else None}, rows {(len(new_steps), pulls, len(new_units))}')

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    # The old leg 0, to compare the unit rows and the kept steps.
    old_steps = {int(s['seq']): s for s in O['ai_dungeon_step'][1] if int(s['leg']) == 0}
    old_units = [u for u in O['ai_dungeon_step_unit'][1] if int(u['leg']) == 0]
    def unit_key(u):
        return (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3), u['role'])

    # Pull groups 7, 8, 9 and 10 are skipped: their fourteen sludges stay asleep, their rows are gone.
    skip_comments = ('pull group 7', 'pull group 8', 'pull group 9', 'pull group 10')
    skipped = [u for u in old_units if str(old_steps[int(u['seq'])]['comment']) in skip_comments]
    if len(old_units) != 106 or len(skipped) != 14 or len(new_units) != 95:
        errors.append(f'{len(new_units)} unit rows (want 95 = {len(old_units)} - {len(skipped)} + 3 west vines, the plan had 106 '
                      'and 14 skipped; the four larvae move from group 15 to the vines step)')
    skip_pos = [pos(u) for u in skipped]
    if any(str(s['comment']) in skip_comments for s in new_steps.values()):
        errors.append('a skipped pull group (7, 8, 9, 10) still has a pull row')
    if {unit_key(u) for u in skipped} & {unit_key(u) for u in new_units}:
        errors.append('a skipped sludge still has a unit row')

    old_by_comment = {}
    for u in old_units:
        old_by_comment.setdefault(str(old_steps[int(u['seq'])]['comment']), []).append(unit_key(u))
    # The dryad patroller leaves group 13's row for the west vines step (it is the same creature, role 'pack' there).
    dryad_key = (11793,) + tuple(round(c, 3) for c in WEST_DRYAD) + ('pack',)
    if dryad_key not in old_by_comment.get('pull group 13', []):
        errors.append('the old group 13 row no longer names the dryad patroller (the test expects to move it)')
    else:
        old_by_comment['pull group 13'].remove(dryad_key)
    by_new = {}
    for u in new_units:
        by_new.setdefault(int(u['seq']), []).append(u)
    # The four Vile Larvae within LARVA_JOIN_YD of a vine leave group 15's row for the vines step (role 'patrol' there).
    vine_keys = [k for k in old_by_comment.get('pull group 14', []) if k[0] == 12220]
    for k in [k for k in old_by_comment.get('pull group 15', []) if k[0] == 12218 and
              min(math.dist(k[1:4], v[1:4]) for v in vine_keys) <= LARVA_JOIN_YD]:
        old_by_comment['pull group 15'].remove(k)
    for q, s in new_steps.items():
        if s['kind'] in ('pull', 'boss') and not by_new.get(q):
            errors.append(f'leg 0 seq {q} is a {s["kind"]} without unit rows')
    for q, us in by_new.items():
        if q not in new_steps:
            errors.append(f'unit rows on a leg 0 seq {q} with no step')
        elif new_steps[q]['kind'] == 'pull' and str(new_steps[q]['comment']) == WEST_VINES_COMMENT:
            want = [(12220, x, y, z, 'pack') for x, y, z in WEST_VINES] + [(11793,) + WEST_DRYAD + ('patrol',)]
            if sorted(unit_key(u) for u in us) != sorted(want):
                errors.append(f'leg 0 seq {q} ({WEST_VINES_COMMENT}): the units are not the three west vines and the dryad patrol')
        elif new_steps[q]['kind'] == 'pull':
            want = list(old_by_comment.get(str(new_steps[q]['comment']), []))
            if str(new_steps[q]['comment']) == 'pull group 14':
                # The old rows (three vines and the 13533 patrol) plus a patrol row for every Vile Larva 12218 within LARVA_JOIN_YD
                # of a vine (live run 7), read from the spawns.
                vines14 = [k[1:4] for k in want if k[0] == 12220]
                want += [(12218, round(sp['x'], 3), round(sp['y'], 3), round(sp['z'], 3), 'patrol')
                         for sp in P.read_spawns(349)[0] if int(sp['entry']) == 12218 and
                         min(math.dist((sp['x'], sp['y'], sp['z']), v) for v in vines14) <= LARVA_JOIN_YD]
                if len(want) != len(old_by_comment['pull group 14']) + 4:
                    errors.append('the larvae within the join range of a vine are not four')
            if sorted(unit_key(u) for u in us) != sorted(want):
                errors.append(f'leg 0 seq {q} ({new_steps[q]["comment"]}): the units are not the plan\'s')
    # The vines step's entries gain the larvae and the patroller (the larva check above); its other columns are unchanged.
    row = lambda s: (s['kind'], str(s['comment']), str(s['entry']),
                     '' if str(s['comment']) == 'pull group 14' else str(s['entries']), round(float(s['radius']), 3),
                     pos(s), int(s['flags']), int(s['item']))
    if sorted(row(s) for s in new_steps.values() if s['kind'] != 'move' and str(s['comment']) != WEST_VINES_COMMENT) != \
            sorted(row(s) for s in old_steps.values() if s['kind'] != 'move' and str(s['comment']) not in skip_comments):
        errors.append('a pull or boss row of leg 0 changed (the rows keep their radius, entries and point; groups 7-10 are gone)')
    added = [s for s in new_steps.values() if s['kind'] == 'move' and
             not any(row(s) == row(o) for o in old_steps.values())]
    # The old leg 0 less the four skipped pull rows, plus fifteen new moves: three stands (groups 6, 11 and 12), seven bypass moves
    # and five route points (the entrance split and the way to the stands).
    # And one new pull: the west vines.
    # And one more stand: the group 12 stand is repeated after the group 14 pull.
    if len(new_steps) != len(old_steps) - len(skip_comments) + 17 or len(added) != 16:
        errors.append(f'{len(new_steps)} steps from {len(old_steps)} less {len(skip_comments)} skipped pulls, {len(added)} of the new rows '
                      'are new moves (want 16 added and the west vines pull, 50 steps)')
    errors.extend(_maraudon_group14_errors(new_steps, by_new))
    errors.extend(_maraudon_larva_errors(new_steps, by_new))
    errors.extend(_maraudon_west_vines_errors(new_steps, by_new, skip_pos))

    # Hops: no move-to-move hop of leg 0 over 60 yd (the loader's warning); the old plan had one, seq 0 to 6.
    prev = None
    prev_q = None
    for q in sorted(new_steps):
        s = new_steps[q]
        if s['kind'] in ('move', 'move_direct', 'move_hop_exact'):
            if prev is not None and math.dist(pos(prev), pos(s)) > 60.0:
                errors.append(f'move seq {q} is {math.dist(pos(prev), pos(s)):.1f} yd from the move before it')
            # Every hop, not only its end points: the segment, sampled every 1 yd, stays 23.0 yd or more from each skipped
            # sludge. The navmesh's one neck, (931,-262) to (918,-256), is named in the message if it fails.
            if prev is not None:
                a, b = pos(prev), pos(s)
                steps_n = max(1, math.ceil(math.dist(a, b)))
                hop_min = min(math.dist(tuple(a[k] + (b[k] - a[k]) * i / steps_n for k in range(3)), p)
                              for i in range(steps_n + 1) for p in skip_pos)
                if hop_min < 23.0:
                    neck = ' (this is the one neck hop (931,-262) -> (918,-256))' \
                        if (round(a[0]), round(a[1]), round(b[0]), round(b[1])) == (931, -262, 918, -256) else ''
                    errors.append(f'hop seq {prev_q} -> {q} ({prev["comment"]} -> {s["comment"]}) passes {hop_min:.1f} yd '
                                  f'from a skipped sludge (want 23.0 or more){neck}')
            prev = s
            prev_q = q

    # The sludge pulls kept (groups 6 and 11): a stand right before, 19-25 yd from the nearest own sludge, over 30 yd from every
    # live unit (the later packs, the skipped sludges and every other leg's).
    spawns, _ = P.read_spawns(349)
    other_legs_units = [pos(u) for u in O['ai_dungeon_step_unit'][1] if int(u['leg']) != 0]
    order = ['pull group 6', 'pull group 11']
    keys = []
    for comment in order:
        found = [q for q, s in new_steps.items() if s['kind'] == 'pull' and str(s['comment']) == comment]
        if len(found) != 1:
            errors.append(f'{comment}: {len(found)} rows, not one')
            continue
        keys.append(found[0])
    if len(keys) != 2 or keys != sorted(keys):
        errors.append('the sludge pulls are not in the order groups 6, 11')
        keys = []
    for q in keys:
        pull = new_steps[q]
        own = by_new[q]
        if any(str(u['entry']) != '12222' for u in own):
            errors.append(f'{pull["comment"]}: a unit is not a Creeping Sludge 12222')
        for u in own:
            if math.dist(pos(pull), pos(u)) > float(pull['radius']):
                errors.append(f'{pull["comment"]}: unit {u["entry"]} is outside the pull radius')
        for other, us in by_new.items():
            if other != q:
                for u in us:
                    if u['role'] != 'patrol' and math.dist(pos(pull), pos(u)) <= float(pull['radius']):
                        errors.append(f'{pull["comment"]}: a unit of seq {other} stands inside its radius')
        stand = new_steps.get(q - 1)
        if stand is None or stand['kind'] != 'move' or str(stand['comment']) != 'pull stand':
            errors.append(f'{pull["comment"]} has no pull stand right before it')
            continue
        nearest = min(math.dist(pos(stand), pos(u)) for u in own)
        if not 19.0 <= nearest <= 25.0:
            errors.append(f'{pull["comment"]}: the stand is {nearest:.1f} yd from its nearest sludge (want 19-25)')
        later = [pos(u) for k, us in by_new.items() if k > q for u in us] + skip_pos + other_legs_units
        live = min(math.dist(pos(stand), p) for p in later)
        if live <= 30.0:
            errors.append(f'{pull["comment"]}: the stand is {live:.1f} yd from the next live pack')
    if keys and keys[1] != keys[0] + 2:
        errors.append('pull group 11 does not follow pull group 6')
    # The skipped sludges stay asleep: the bypass moves right after pull group 11 (up to the next pull) are 25 yd or more from
    # every one of them in 3D, so is every other kept row of this leg and of every other leg, and no kept pull's radius reaches one.
    if keys:
        bypass = []
        for q in range(keys[1] + 1, len(new_steps)):
            if new_steps[q]['kind'] == 'pull' and str(new_steps[q]['comment']) == WEST_VINES_COMMENT and len(bypass) == 2:
                continue  # the west vines are pulled between the second and the third bypass point
            if new_steps[q]['kind'] != 'move' or str(new_steps[q]['comment']) != 'bypass path':
                break
            bypass.append(q)
        after = new_steps.get(keys[1] + 2 + len(bypass), {}).get('comment')
        pull14 = new_steps.get(keys[1] + 3 + len(bypass), {}).get('comment')
        if len(bypass) != 7 or after != 'pull stand' or pull14 != 'pull group 14':
            errors.append(f'{len(bypass)} bypass moves after pull group 11, then {after}, then {pull14} '
                          '(want seven with the west vines pull after the second, a pull stand, then pull group 14)')
        for q in bypass:
            near = min(math.dist(pos(new_steps[q]), p) for p in skip_pos)
            if near < 25.0:
                errors.append(f'bypass move seq {q} is {near:.1f} yd from a skipped sludge (want 25 or more)')
        errors.extend(_maraudon_pool_errors(new_steps, keys[1]))
    for q, s in new_steps.items():
        near = min(math.dist(pos(s), p) for p in skip_pos)
        if near < 25.0:
            errors.append(f'leg 0 seq {q} ({s["comment"]}) is {near:.1f} yd from a skipped sludge')
        if s['kind'] == 'pull' and near <= float(s['radius']):
            errors.append(f'leg 0 seq {q} ({s["comment"]}) pulls a skipped sludge')
    for s in O['ai_dungeon_step'][1]:
        if int(s['leg']) != 0 and min(math.dist(pos(s), p) for p in skip_pos) < 25.0:
            errors.append(f'leg {s["leg"]} seq {s["seq"]} is within 25 yd of a skipped sludge')
    for p in skip_pos:
        if not any(math.dist(p, (float(sp['x']), float(sp['y']), float(sp['z']))) < 0.01 for sp in spawns):
            errors.append(f'a skipped sludge at {p} is not a spawn of map 349')
    # Every spawn the units name is a real spawn of map 349.
    spawn_keys = {(int(sp['entry']), round(float(sp['x']), 3), round(float(sp['y']), 3), round(float(sp['z']), 3))
                  for sp in spawns}
    for u in new_units:
        if unit_key(u)[:4] not in spawn_keys and u['role'] != 'patrol':
            errors.append(f'unit {u["entry"]} at {unit_key(u)[1:4]} is not a spawn')

    # Replay: the old plan's rows, then the migration twice. Leg 0 changes, every other row stays.
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_step (plan TEXT, leg INTEGER, seq INTEGER, kind TEXT, entry INTEGER,'
                         ' x REAL, y REAL, z REAL, radius REAL, item INTEGER, param INTEGER, flags INTEGER,'
                         ' timeout_s INTEGER, entries TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_step_unit (plan TEXT, leg INTEGER, seq INTEGER, idx INTEGER,'
                         ' entry INTEGER, x REAL, y REAL, z REAL, role TEXT, comment TEXT);')
        scols = ['plan', 'leg', 'seq', 'kind', 'entry', 'x', 'y', 'z', 'radius', 'item', 'param', 'flags', 'timeout_s',
                 'entries', 'comment']
        ucols = ['plan', 'leg', 'seq', 'idx', 'entry', 'x', 'y', 'z', 'role', 'comment']
        for s in O['ai_dungeon_step'][1]:
            db.execute('INSERT INTO ai_dungeon_step VALUES (%s)' % ','.join('?' * len(scols)), [s[c] for c in scols])
        for u in O['ai_dungeon_step_unit'][1]:
            db.execute('INSERT INTO ai_dungeon_step_unit VALUES (%s)' % ','.join('?' * len(ucols)), [u[c] for c in ucols])
        db.execute("INSERT INTO ai_dungeon_step VALUES ('other_plan', 0, 0, 'move', 0, 1, 2, 3, 0, 0, 0, 0, 0, '', 'x')")
        db.execute("INSERT INTO ai_dungeon_step_unit VALUES ('other_plan', 0, 1, 0, 1, 1, 2, 3, 'pack', '')")
        rest_steps = "SELECT * FROM ai_dungeon_step WHERE leg <> 0 OR plan <> 'maraudon_orange' ORDER BY 1,2,3"
        rest_units = "SELECT * FROM ai_dungeon_step_unit WHERE leg <> 0 OR plan <> 'maraudon_orange' ORDER BY 1,2,3,4"
        other_steps, other_units = db.execute(rest_steps).fetchall(), db.execute(rest_units).fetchall()
        sql = text.replace('START TRANSACTION;', 'BEGIN;')
        want = (len(new_steps), len(new_units))
        for run in (1, 2):
            db.executescript(sql)
            got = (db.execute("SELECT COUNT(*) FROM ai_dungeon_step WHERE plan = 'maraudon_orange' AND leg = 0"
                              ).fetchone()[0],
                   db.execute("SELECT COUNT(*) FROM ai_dungeon_step_unit WHERE plan = 'maraudon_orange' AND leg = 0"
                              ).fetchone()[0])
            if got != want:
                errors.append(f'after run {run} leg 0 holds {got} steps/units, not {want}')
            if db.execute(rest_steps).fetchall() != other_steps:
                errors.append(f'run {run} changed a step of another leg or plan')
            if db.execute(rest_units).fetchall() != other_units:
                errors.append(f'run {run} changed a unit of another leg or plan')
    return errors


# TBF #928: the first live Zul'Farrak run (a test server, 2026-12-06) and what its migration fixes.
ZF_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_06_00_tortoisebots_plan_zulfarrak_leg9_fix.sql')
ZF_LONG_HOP_YD = 60.0          # DungeonPlanPolicy.h CountLongHops: kLongHopYd of the loader's warning
ZF_USE_REACH_YD = 5.0          # INTERACTION_DISTANCE 5.5 minus kInteractMargin 0.5 (RemoteCommanderTasks.h)
ZF_ARRIVE_YD = 3.0             # kArriveYd (DungeonRunPolicy.h): a walk is done this close to its point
ZF_STAND_MAX_YD = ZF_USE_REACH_YD - ZF_ARRIVE_YD   # a chest stand this far from its chest keeps the arrived bot in reach
ZF_FIX_LEGS = (9, 11)          # the only legs the fix migration may write
# The return from the north pulls: the dry east bank of leg 9's pool, read on map 209's navmesh tiles
# (every point 0 yd off the mesh, no hop across a water polygon; the hop from (1706 1206) to the leg 10 start keeps 2 yd).
ZF_RETURN = [(1706.0, 1206.0, 9.15), (1690.667, 1199.733, 9.433)]


def _split_sql_statements(text):
    """Split SQL text into statements on ';' outside single quotes, backticks and comments."""
    out, buf = [], []
    i, n = 0, len(text)
    in_sq = in_bt = False
    while i < n:
        ch = text[i]
        if in_sq:
            buf.append(ch)
            if ch == "'" and i + 1 < n and text[i + 1] == "'":
                buf.append(text[i + 1])
                i += 2
                continue
            if ch == '\\' and i + 1 < n:
                buf.append(text[i + 1])
                i += 2
                continue
            if ch == "'":
                in_sq = False
        elif in_bt:
            buf.append(ch)
            if ch == '`':
                in_bt = False
        elif ch == '-' and i + 1 < n and text[i + 1] == '-':
            while i < n and text[i] != '\n':
                i += 1
            continue
        elif ch == '/' and i + 1 < n and text[i + 1] == '*':
            end = text.find('*/', i + 2)
            i = n if end == -1 else end + 2
            continue
        elif ch == "'":
            in_sq = True
            buf.append(ch)
        elif ch == '`':
            in_bt = True
            buf.append(ch)
        elif ch == ';':
            stmt = ''.join(buf).strip()
            if stmt:
                out.append(stmt)
            buf = []
        else:
            buf.append(ch)
        i += 1
    stmt = ''.join(buf).strip()
    if stmt:
        out.append(stmt)
    return out


def _split_outside(text, sep_pattern):
    """Split `text` on `sep_pattern` only at parenthesis depth 0 outside quotes."""
    rx = re.compile(sep_pattern, re.I)
    out, start = [], 0
    i, n = 0, len(text)
    in_sq = in_bt = False
    depth = 0
    while i < n:
        ch = text[i]
        if in_sq:
            if ch == "'" and i + 1 < n and text[i + 1] == "'":
                i += 2
                continue
            if ch == '\\' and i + 1 < n:
                i += 2
                continue
            if ch == "'":
                in_sq = False
        elif in_bt:
            if ch == '`':
                in_bt = False
        elif ch == "'":
            in_sq = True
        elif ch == '`':
            in_bt = True
        elif ch == '(':
            depth += 1
        elif ch == ')':
            depth = max(0, depth - 1)
        elif depth == 0:
            m = rx.match(text, i)
            if m:
                out.append(text[start:i].strip())
                i = m.end()
                start = i
                continue
        i += 1
    out.append(text[start:].strip())
    return out


def _parse_sql_literal(expr):
    """Parse a SQL string or numeric literal; returns None if not a simple literal."""
    expr = expr.strip()
    if len(expr) >= 2 and expr[0] == "'" and expr[-1] == "'":
        inner = expr[1:-1]
        # verify no unescaped single quote inside
        i, n, buf = 0, len(inner), []
        while i < n:
            if inner[i] == "'":
                if i + 1 < n and inner[i + 1] == "'":
                    buf.append("'")
                    i += 2
                    continue
                return None
            buf.append(inner[i])
            i += 1
        return ''.join(buf)
    if re.fullmatch(r"-?\d+(?:\.\d+)?", expr):
        return float(expr) if '.' in expr else int(expr)
    return None


# The shipped schema's defaults (forever/sql/world/2026_11_20_00_tortoisebots_plans.sql, plus `door` from
# 2026_11_23_01_tortoisebots_step_door.sql): an INSERT may omit these columns and the server fills them, so the overlay must carry
# them too or clearance reads a missing `flags`. None: the column has no default, so its INSERT must name it (the server rejects the
# INSERT that leaves it out).
STEP_COLUMNS = {'plan': None, 'leg': None, 'seq': None, 'kind': None, 'entry': 0, 'x': 0, 'y': 0, 'z': 0, 'radius': 0, 'item': 0,
                'param': 0, 'door': 0, 'flags': 0, 'timeout_s': 0, 'entries': '', 'comment': ''}
UNIT_COLUMNS = {'plan': None, 'leg': None, 'seq': None, 'idx': None, 'entry': None, 'x': None, 'y': None, 'z': None,
                'role': 'pack', 'comment': ''}
# The same schema's unsigned columns: MySQL evaluates `col - n` as a bigint unsigned, so a subtrahend above the row's value aborts
# the statement with error 1690 (BIGINT UNSIGNED value is out of range) instead of matching no row.
UNSIGNED_COLUMNS = {
    'ai_dungeon_step': {'leg', 'seq', 'entry', 'item', 'param', 'flags', 'timeout_s'},
    'ai_dungeon_step_unit': {'leg', 'seq', 'idx', 'entry'},
}


def _canonical_col(col, columns, source, stmt):
    """The schema's spelling of a column (MySQL resolves a column name case-insensitively), or raise for a column it has not."""
    name = col.lower()
    if name not in columns:
        raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
    return name


def _canonical_row(row, columns, source, stmt):
    """The row keyed by the schema's column names; an unknown column, or the same column named twice, raises."""
    out = {}
    for col, value in row.items():
        name = _canonical_col(col, columns, source, stmt)
        if name in out:
            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
        out[name] = value
    return out


def _fill_schema_defaults(row, columns, source, stmt):
    """Add every defaulted column the INSERT left out (a column whose default is None must be in the INSERT: the server needs it)."""
    for col, default in columns.items():
        if col not in row:
            if default is None:
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            row[col] = default


def _apply_duplicate_update(row, values_row, text, source, stmt, columns):
    """Apply an INSERT's ON DUPLICATE KEY UPDATE assignments to the row already in the table: `col` = VALUES(`col`) takes the
    inserted tuple's value, a literal sets it, `col` = `col` changes nothing; any other expression raises, so the overlay never
    validates a row the server will not load. A `plan` assignment is a cross-plan move the overlay cannot model: it raises."""
    for item in _split_outside(text, r"\s*,\s*"):
        mc = re.match(r"^`?(\w+)`?\s*=\s*(.+)$", item, re.S)
        if not mc:
            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
        col, rhs = _canonical_col(mc.group(1), columns, source, stmt), mc.group(2).strip()
        if col == 'plan':
            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")   # a row changing plan: not modelled (TBF #1098)
        if (mv := re.fullmatch(r"VALUES\s*\(\s*`?(\w+)`?\s*\)", rhs, re.I)):
            row[col] = values_row[_canonical_col(mv.group(1), columns, source, stmt)]
        elif (lit := _parse_sql_literal(rhs)) is not None:
            row[col] = lit
        elif (mb := re.fullmatch(r"`?(\w+)`?\s*\|\s*(\d+)", rhs)) and _canonical_col(mb.group(1), columns, source, stmt) == col:
            row[col] = int(row[col]) | int(mb.group(2))
        elif re.fullmatch(rf"`?{re.escape(col)}`?", rhs, re.I):
            pass
        else:
            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")


def _split_values_tuples(text, source, stmt):
    """The top-level `(...)` tuples of an INSERT's VALUES text, whatever the line breaks or separators: quote-aware, and any text
    between tuples other than commas or whitespace raises (the overlay never drops a tuple it cannot read)."""
    out, depth, start, in_sq, i = [], 0, None, False, 0
    while i < len(text):
        ch = text[i]
        if in_sq:
            if ch == '\\' and i + 1 < len(text):
                i += 2
                continue
            if ch == "'":
                if i + 1 < len(text) and text[i + 1] == "'":
                    i += 2
                    continue
                in_sq = False
        elif ch == "'":
            in_sq = True
        elif ch == '(':
            if depth == 0:
                start = i
            depth += 1
        elif ch == ')':
            depth -= 1
            if depth == 0 and start is not None:
                out.append(text[start:i + 1])
                start = None
            elif depth < 0 or start is None:
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
        elif depth == 0 and not ch.isspace() and ch != ',':
            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
        i += 1
    if depth != 0 or not out:
        raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
    return out


def _where_clauses(where):
    """The AND-separated clauses of a WHERE, keeping a `BETWEEN a AND b` range's own AND with it."""
    out = []
    for clause in _split_outside(where, r"\s+AND\s+"):
        if out and re.fullmatch(r"\d+", clause) and re.search(r"\bBETWEEN\s+\d+$", out[-1], re.I):
            out[-1] += " AND " + clause
        else:
            out.append(clause)
    return out


def apply_migration(rows, units, text, name, source='<migration>'):
    """Apply every DELETE, INSERT and UPDATE of `ai_dungeon_step` / `ai_dungeon_step_unit` for plan `name`.

    An INSERT of a key the table already holds takes its ON DUPLICATE KEY UPDATE assignments (or, with INSERT IGNORE, leaves the row);
    a plain INSERT there raises, since the server would not load it. A ROLLBACK puts the rows back to the BEGIN: the server keeps
    only the committed ones, so the overlay never validates rows a rolled-back migration left behind (TBF #1098). Savepoints are
    not modelled: `ROLLBACK TO` raises. A file that ends inside an open transaction raises too: the client discards that
    transaction, so none of its writes load."""
    rows = {k: dict(v) for k, v in rows.items()}
    units = [dict(u) for u in units]
    snapshot = None   # the rows at BEGIN: a ROLLBACK restores them (MySQL keeps a rolled-back transaction's writes nowhere)
    for stmt in _split_sql_statements(text):
        if re.match(r"^(?:START\s+TRANSACTION|BEGIN)\b", stmt, re.I):
            # MySQL has no nested transactions: a second BEGIN commits the open one, so the current rows become the snapshot
            snapshot = ({k: dict(v) for k, v in rows.items()}, [dict(u) for u in units])
            continue
        if re.match(r"^COMMIT\b", stmt, re.I):
            snapshot = None
            continue
        if re.match(r"^ROLLBACK\b", stmt, re.I):
            if re.match(r"^ROLLBACK\s+(?:TO|AND)\b", stmt, re.I):
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")   # savepoint / chained rollback: not modelled
            if snapshot is not None:
                rows, units = snapshot
                snapshot = None
            continue
        if re.match(r"^(?:ALTER\s+TABLE|CREATE\s+TABLE|DROP\s+TABLE|SET)\b", stmt, re.I):
            continue
        m_del = re.match(r"^DELETE\s+FROM\s+`?(\w+)`?\s+WHERE\s+(.+)$", stmt, re.I | re.S)
        if m_del:
            tbl, where = m_del.group(1), m_del.group(2)
            if tbl not in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
                continue
            plan_val = leg = leg_in = seq_eq = seq_ge = seq_lt = seq_le = seq_gt = seq_between = idx_eq = None
            for clause in _where_clauses(where):
                if (mc := re.fullmatch(r"`?plan`?\s*=\s*'([^']*)'", clause, re.I)):
                    plan_val = mc.group(1)
                elif (mc := re.fullmatch(r"`?leg`?\s*=\s*(\d+)", clause, re.I)):
                    leg = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?leg`?\s+IN\s*\(\s*([\d,\s]+)\)", clause, re.I)):
                    leg_in = {int(x) for x in mc.group(1).split(',') if x.strip()}
                elif (mc := re.fullmatch(r"`?seq`?\s*=\s*(\d+)", clause, re.I)):
                    seq_eq = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?seq`?\s*>=\s*(\d+)", clause, re.I)):
                    seq_ge = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?seq`?\s*<\s*(\d+)", clause, re.I)):
                    seq_lt = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?seq`?\s*<=\s*(\d+)", clause, re.I)):
                    seq_le = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?seq`?\s*>\s*(\d+)", clause, re.I)):
                    seq_gt = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?seq`?\s+BETWEEN\s+(\d+)\s+AND\s+(\d+)", clause, re.I)):
                    seq_between = (int(mc.group(1)), int(mc.group(2)))
                elif (mc := re.fullmatch(r"`?idx`?\s*=\s*(\d+)", clause, re.I)):
                    idx_eq = int(mc.group(1))
                else:
                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            if plan_val is None:
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            if plan_val != name:
                continue

            def _match_del(rl, rq):
                if leg is not None and rl != leg:
                    return False
                if leg_in is not None and rl not in leg_in:
                    return False
                if seq_eq is not None and rq != seq_eq:
                    return False
                if seq_ge is not None and rq < seq_ge:
                    return False
                if seq_lt is not None and rq >= seq_lt:
                    return False
                if seq_le is not None and rq > seq_le:
                    return False
                if seq_gt is not None and rq <= seq_gt:
                    return False
                if seq_between is not None and not seq_between[0] <= rq <= seq_between[1]:
                    return False
                return True

            if tbl == 'ai_dungeon_step':
                if idx_eq is not None:
                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")   # idx is a unit column
                rows = {k: v for k, v in rows.items() if not _match_del(k[0], k[1])}
            else:
                units = [u for u in units if not (_match_del(int(u['leg']), int(u['seq']))
                                                 and (idx_eq is None or int(u['idx']) == idx_eq))]
            continue

        m_ins = re.match(r"^INSERT(?:\s+IGNORE)?\s+INTO\s+`?(\w+)`?\s*\(([^)]*)\)\s*VALUES\s+(.+)$", stmt, re.I | re.S)
        if m_ins:
            tbl = m_ins.group(1)
            if tbl not in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
                continue
            ignore = bool(re.match(r"^INSERT\s+IGNORE", stmt, re.I))
            values = m_ins.group(3)
            m_dup = re.search(r"\bON\s+DUPLICATE\s+KEY\s+UPDATE\s+(.+)$", values, re.I | re.S)
            dup_part = m_dup.group(1).strip() if m_dup else None
            if m_dup:
                values = values[:m_dup.start()]
            tuples = _split_values_tuples(values, source, stmt)
            norm = (re.sub(r"\)\s*VALUES\s*", ") VALUES\n", stmt[:m_ins.start(3)], count=1, flags=re.I)
                    + ",\n".join(tuples) + ";\n")
            norm = re.sub(r"^INSERT\s+IGNORE\s+", "INSERT ", norm, count=1, flags=re.I)   # the parser knows the plain form
            parsed = P.parse_sql(norm)
            if tbl not in parsed or len(parsed[tbl][1]) != len(tuples):
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")   # a tuple the parser did not read is never dropped
            cols = STEP_COLUMNS if tbl == 'ai_dungeon_step' else UNIT_COLUMNS
            inserted = [_canonical_row(r, cols, source, stmt) for r in parsed[tbl][1]]
            for r in inserted:
                _fill_schema_defaults(r, cols, source, stmt)   # the columns this INSERT leaves out load with the schema's default
            if tbl == 'ai_dungeon_step':
                for s in inserted:
                    if s.get('plan') != name:
                        continue
                    key = (int(s['leg']), int(s['seq']))
                    if key in rows:
                        # the server applies the ON DUPLICATE KEY UPDATE to the row already there (IGNORE keeps it untouched)
                        if dup_part:
                            _apply_duplicate_update(rows[key], s, dup_part, source, stmt, cols)
                            new_key = (int(rows[key]['leg']), int(rows[key]['seq']))
                            if new_key != key:
                                if new_key in rows:   # the primary key: the server rejects the INSERT too
                                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
                                rows[new_key] = rows.pop(key)
                        elif not ignore:
                            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
                    else:
                        rows[key] = dict(s)
            else:
                by_key = {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in units}
                for u in inserted:
                    if u.get('plan') != name:
                        continue
                    key = (int(u['leg']), int(u['seq']), int(u['idx']))
                    if key in by_key:
                        if dup_part:
                            _apply_duplicate_update(by_key[key], u, dup_part, source, stmt, cols)
                            new_key = (int(by_key[key]['leg']), int(by_key[key]['seq']), int(by_key[key]['idx']))
                            if new_key != key:
                                if new_key in by_key:   # the primary key: the server rejects the INSERT too
                                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
                                by_key[new_key] = by_key.pop(key)
                        elif not ignore:
                            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
                    else:
                        units.append(dict(u))
                        by_key[key] = units[-1]
            continue

        m_upd = re.match(r"^UPDATE\s+`?(\w+)`?\s+SET\s+", stmt, re.I | re.S)
        if m_upd and m_upd.group(1) in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
            tbl = m_upd.group(1)
            parts = _split_outside(stmt[m_upd.end():], r"\s+WHERE\s+")   # a quoted SET value may hold the word WHERE
            if len(parts) < 2:
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            set_part, where_part = parts[0], " WHERE ".join(parts[1:])
            plan_val = leg = leg_in = seq = seq_in = kind = None
            abs_guards, col_guards = [], []
            for clause in _split_outside(where_part, r"\s+AND\s+"):
                if (mc := re.fullmatch(r"`?plan`?\s*=\s*'([^']*)'", clause, re.I)):
                    plan_val = mc.group(1)
                elif (mc := re.fullmatch(r"`?leg`?\s*=\s*(\d+)", clause, re.I)):
                    leg = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?leg`?\s+IN\s*\(\s*([\d,\s]+)\)", clause, re.I)):
                    leg_in = {int(x) for x in mc.group(1).split(',') if x.strip()}
                elif (mc := re.fullmatch(r"`?seq`?\s*=\s*(\d+)", clause, re.I)):
                    seq = int(mc.group(1))
                elif (mc := re.fullmatch(r"`?seq`?\s+IN\s*\(\s*([\d,\s]+)\)", clause, re.I)):
                    seq_in = {int(x) for x in mc.group(1).split(',') if x.strip()}
                elif (mc := re.fullmatch(r"`?kind`?\s*=\s*'([^']*)'", clause, re.I)):
                    kind = mc.group(1)
                elif (mc := re.fullmatch(
                        r"ABS\(\s*(?:CAST\(\s*`?(\w+)`?\s+AS\s+SIGNED\s*\)|`?(\w+)`?)\s*-\s*\(?\s*([-\d.]+)\s*\)?\s*\)"
                        r"\s*<\s*([-\d.]+)", clause, re.I)):
                    # the last field is True when the guard casts the column to signed: MySQL then subtracts signed, so a
                    # value below the subtrahend is -n (no error) instead of aborting the unsigned subtraction
                    abs_guards.append((mc.group(1) or mc.group(2), float(mc.group(3)), float(mc.group(4)), bool(mc.group(1))))
                elif (mc := re.fullmatch(r"`?(\w+)`?\s*=\s*('[^']*'|[-\d.]+)", clause, re.I)) and mc.group(1).lower() not in (
                        'plan', 'leg', 'seq', 'kind'):
                    col_guards.append((_canonical_col(mc.group(1), STEP_COLUMNS if tbl == 'ai_dungeon_step' else UNIT_COLUMNS,
                                                      source, stmt), _parse_sql_literal(mc.group(2))))
                else:
                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            if plan_val is None or (seq is None and seq_in is None) or (leg is None and leg_in is None):
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            cols = STEP_COLUMNS if tbl == 'ai_dungeon_step' else UNIT_COLUMNS
            assigns = []
            for item in _split_outside(set_part, r"\s*,\s*"):
                mc = re.match(r"^`?(\w+)`?\s*=\s*(.+)$", item, re.S)
                if not mc:
                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
                col, rhs = _canonical_col(mc.group(1), cols, source, stmt), mc.group(2).strip()
                lit = _parse_sql_literal(rhs)
                if lit is not None:
                    assigns.append((col, 'set', lit))
                elif (mb := re.fullmatch(r"`?(\w+)`?\s*\|\s*(\d+)", rhs)) and _canonical_col(mb.group(1), cols, source, stmt) == col:
                    assigns.append((col, 'bitor', int(mb.group(2))))
                elif (mc := re.fullmatch(r"CONCAT\s*\(\s*`?(\w+)`?\s*,\s*('[^']*')\s*\)", rhs, re.I)) and \
                        _canonical_col(mc.group(1), cols, source, stmt) == col:
                    assigns.append((col, 'append', _parse_sql_literal(mc.group(2))))
                else:
                    raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            if any(col == 'plan' for col, _op, _val in assigns):
                # a row leaving its plan: the destination plan's replay never sees it, so the overlay refuses both (TBF #1098)
                raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            if plan_val != name:
                continue

            def _apply_to(row):
                for ac, av, atol, cast in abs_guards:
                    diff = float(row[ac]) - av
                    if diff < 0 and not cast and ac in UNSIGNED_COLUMNS[tbl]:
                        raise ValueError(f"{source}: `{ac}` - {av:g} underflows on the row with `{ac}` = {row[ac]}: the "
                                         f"server aborts the statement (error 1690), so the guard must cast the column")
                    if abs(diff) >= atol:
                        return False
                for gc, gv in col_guards:
                    if isinstance(gv, (int, float)):
                        try:
                            if float(row[gc]) != gv:
                                return False
                        except (TypeError, ValueError):
                            return False
                    elif row[gc] != gv:
                        return False
                for col, op, val in assigns:
                    if op == 'bitor':
                        row[col] = int(row[col]) | val
                    elif op == 'append':
                        row[col] = (row[col] or '') + val
                    else:
                        row[col] = val
                return True

            leg_match = lambda rl: (leg is None or rl == leg) and (leg_in is None or rl in leg_in)
            seq_match = lambda rq: (seq is None or rq == seq) and (seq_in is None or rq in seq_in)
            if tbl == 'ai_dungeon_step':
                for key in [k for k in list(rows) if seq_match(k[1]) and leg_match(k[0])]:
                    row = rows[key]
                    if kind is not None and row['kind'] != kind:
                        continue
                    if not _apply_to(row):
                        continue
                    dest = (int(row['leg']), int(row['seq']))
                    if dest != key:
                        if dest in rows:   # the primary key: the server rejects the UPDATE too
                            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
                        rows.pop(key)
                        rows[dest] = row
            else:
                for u in list(units):
                    if not seq_match(int(u['seq'])) or not leg_match(int(u['leg'])):
                        continue
                    before = (int(u['leg']), int(u['seq']), int(u['idx']))
                    if not _apply_to(u):
                        continue
                    after = (int(u['leg']), int(u['seq']), int(u['idx']))
                    if after != before and any(
                            v is not u and (int(v['leg']), int(v['seq']), int(v['idx'])) == after for v in units):
                        raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
            continue

        if re.search(r"\b(?:ai_dungeon_step|ai_dungeon_step_unit)\b", stmt, re.I):
            raise ValueError(f"{source}: cannot apply: {stmt[:120]}")
    if snapshot is not None:
        # EOF inside an open transaction: the client discards it (nothing from the file loads), so keeping the writes
        # would validate rows the server never holds; fail closed like `ROLLBACK TO` instead of guessing the intent
        raise ValueError(f"{source}: cannot apply: unterminated transaction (no COMMIT or ROLLBACK)")
    return rows, units


def _statement_plan(stmt):
    """The plan a DELETE or UPDATE of a step table writes, or None when its plan predicate cannot be read (quoted or bare)."""
    m_upd = re.match(r"^UPDATE\s+`?\w+`?\s+SET\s+", stmt, re.I | re.S)
    if m_upd:
        parts = _split_outside(stmt[m_upd.end():], r"\s+WHERE\s+")   # a quoted SET value may hold the word WHERE
        if len(parts) < 2:
            return None
        where = " WHERE ".join(parts[1:])
    else:
        m_del = re.match(r"^DELETE\s+FROM\s+`?\w+`?\s+WHERE\s+", stmt, re.I | re.S)
        if not m_del:
            return None
        where = stmt[m_del.end():]
    for clause in _split_outside(where, r"\s+AND\s+"):
        mc = re.fullmatch(r"`?plan`?\s*=\s*'([^']*)'", clause, re.I)
        if mc:
            return mc.group(1)
    return None


def _statement_sets_plan(stmt):
    """True when an UPDATE of a step table assigns the `plan` column: a cross-plan transfer the overlay refuses (TBF #1098)."""
    m_upd = re.match(r"^UPDATE\s+`?\w+`?\s+SET\s+", stmt, re.I | re.S)
    if not m_upd:
        return False
    set_part = _split_outside(stmt[m_upd.end():], r"\s+WHERE\s+")[0]   # a quoted SET value may hold the word WHERE
    return any(re.match(r"^`?plan`?\s*=", item, re.I) for item in _split_outside(set_part, r"\s*,\s*"))


def _writes_plan_steps(text, name):
    """True when `text` has an INSERT, DELETE or UPDATE of the step tables for plan `name`.

    The plan predicate counts quoted and bare (`` WHERE `plan` = 'x' `` and `WHERE plan = 'x'`). A DELETE or UPDATE whose plan
    predicate cannot be read counts as this plan's: `apply_migration` then raises instead of the overlay skipping a valid
    migration (TBF #1098). A statement naming another plan is not ours and stays out, so its shapes still cannot fail this plan --
    except a cross-plan move (an UPDATE that assigns `plan`): it changes both plans, and apply_migration refuses it rather than
    passing the destination plan without the row. Any other statement writing a step table (REPLACE INTO, a shape the parser does
    not model) counts as this plan's too, so apply_migration raises instead of the overlay passing stale rows."""
    for stmt in _split_sql_statements(text):
        if not re.search(r"\b(?:ai_dungeon_step|ai_dungeon_step_unit)\b", stmt, re.I):
            continue
        if re.match(r"^INSERT(?:\s+IGNORE)?\s+INTO\s+`?(?:ai_dungeon_step|ai_dungeon_step_unit)`?\b", stmt, re.I):
            if not re.match(r"^INSERT(?:\s+IGNORE)?\s+INTO\s+`?(?:ai_dungeon_step|ai_dungeon_step_unit)`?\s*\([^)]*\)\s*VALUES\b",
                            stmt, re.I | re.S):
                return True   # INSERT ... SELECT or another form the parser cannot read: apply_migration raises
            if f"'{name}'" in stmt:
                return True
        elif re.match(r"^(?:DELETE\s+FROM|UPDATE)\s+`?(?:ai_dungeon_step|ai_dungeon_step_unit)`?\b", stmt, re.I):
            if _statement_plan(stmt) in (None, name) or _statement_sets_plan(stmt):
                return True
        elif re.match(r"^(?:START\s+TRANSACTION|BEGIN|COMMIT|ROLLBACK|ALTER\s+TABLE|CREATE\s+TABLE|DROP\s+TABLE|SET)\b", stmt, re.I):
            continue   # schema and session statements: apply_migration skips them too
        else:
            return True
    return False


def final_plan(name, skip=()):
    """(steps {(leg, seq): row}, units [row]) of `name` after its newest plan file and every later migration naming it.

    `skip` (a name, a path, or a fragment of a name) leaves migrations out: the plan as it was before them."""
    base_path, _mp = shipped()[name]
    with open(base_path, encoding='utf-8') as f:
        base_text = f.read()
    # the whole base file in statement order: a base that inserts its rows and then updates them loads the updated ones
    rows, units = apply_migration({}, [], base_text, name, source=os.path.basename(base_path))
    skip_set = {skip} if isinstance(skip, str) else set(skip)
    base_name = os.path.basename(base_path)
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*.sql'))):
        bname = os.path.basename(path)
        if bname <= base_name or any(s == path or s in bname for s in skip_set):
            continue
        with open(path, encoding='utf-8') as f:
            text = f.read()
        if not _writes_plan_steps(text, name):
            continue
        rows, units = apply_migration(rows, units, text, name, source=bname)
    return rows, units


def zf_apply_fix(rows, units, text):
    """The zulfarrak step and unit rows after the fix migration: thin wrapper over `apply_migration`."""
    return apply_migration(rows, units, text, 'zulfarrak')


def zf_xyz(row):
    return (float(row['x']), float(row['y']), float(row['z']))


def test_zulfarrak_leg9_and_chest_fix():
    """TBF #928: leg 9 starts at the leg 8 end and has no 260 yd hop, no use_on of the Mallet, a dry way back from the north
    pulls, contiguous rows and unit rows on its pull steps; leg 11's first chest stand is inside the loot reach; the
    migration writes the same rows when it runs twice."""
    problems = []
    base = None
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_zulfarrak.sql'))):
        table = read_plan(path)
        base = ({(int(s['leg']), int(s['seq'])): s for s in table['ai_dungeon_step'][1]},
                [u for u in table['ai_dungeon_step_unit'][1]])
    if base is None:
        return ['no zulfarrak plan file']
    if not os.path.exists(ZF_FIX):
        return [f'{os.path.basename(ZF_FIX)} is missing']
    text = open(ZF_FIX, encoding='utf-8').read()
    rows, units = zf_apply_fix(base[0], base[1], text)
    again_rows, again_units = zf_apply_fix(rows, units, text)
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    if not re.search(r"DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'zulfarrak' AND `leg` = 9;.*?"
                     r"DELETE FROM `ai_dungeon_step` WHERE `plan` = 'zulfarrak' AND `leg` = 9;.*?INSERT INTO `ai_dungeon_step`",
                     text, re.S):
        problems.append('the migration does not delete the leg 9 rows (children first) before inserting them')
    if 'DELETE FROM `ai_dungeon_plan`' in text or 'DELETE FROM `ai_dungeon_leg`' in text:
        problems.append('the migration touches more than the leg 9 and leg 11 rows')
    # Every DELETE or UPDATE of a step or unit row names leg 9 or leg 11 (an INSERT is checked by the rows above).
    for m in re.finditer(r"\b(DELETE FROM|UPDATE)\s+`(ai_dungeon_step(?:_unit)?)`(.*?);", text, re.S):
        leg_m = re.search(r"`leg` = (\d+)", m.group(3))
        if leg_m is None or int(leg_m.group(1)) not in ZF_FIX_LEGS:
            named = leg_m.group(1) if leg_m else 'no leg'
            problems.append(f'the migration {m.group(1)} {m.group(2)} rows of {named}, not legs {sorted(ZF_FIX_LEGS)}')
    leg9 = sorted((k[1], v) for k, v in rows.items() if k[0] == 9)
    if [k for k, _ in leg9] != list(range(len(leg9))):
        problems.append(f'leg 9 seqs are not 0..{len(leg9) - 1}: {[k for k, _ in leg9]}')
    if any(r['kind'] == 'use_on' or str(r['item']) == '9240' for _, r in leg9):
        problems.append('leg 9 still uses the Mallet (item 9240 is not in this world)')
    if leg9 and leg9[-1][1]['kind'] != 'boss':
        problems.append('leg 9 does not end on its boss row')
    # The hops the loader counts: a move more than 60 yd from the move before it, over the plan's order.
    order = sorted(rows.items())
    moves = [(k, zf_xyz(r)) for k, r in order if r['kind'] in ('move', 'move_direct')]
    for (ka, a), (kb, b) in zip(moves, moves[1:]):
        if kb[0] == 9 and math.dist(a, b) > ZF_LONG_HOP_YD:
            problems.append(f'leg {kb[0]} seq {kb[1]} is {math.dist(a, b):.0f} yd from the move before it {ka}')
    first = next(r for k, r in leg9 if r['kind'] == 'move')
    leg8_end = zf_xyz(rows[max(k for k in rows if k[0] == 8)])
    if math.dist(zf_xyz(first), leg8_end) > 15.0:
        problems.append(f'leg 9 opens {math.dist(zf_xyz(first), leg8_end):.0f} yd from the leg 8 end {leg8_end}')
    if any(float(r['y']) > 1300.0 for _, r in leg9):
        problems.append('leg 9 still has a row of the old north route (y over 1300)')
    tail = [zf_xyz(r) for _, r in leg9 if r['kind'] == 'move'][-len(ZF_RETURN):]
    if tail != ZF_RETURN:
        problems.append(f'leg 9 does not end its walk on the dry east-bank way {ZF_RETURN}: {tail}')
    for _, r in leg9:
        if r['kind'] == 'pull' and not any(int(u['leg']) == 9 and int(u['seq']) == int(r['seq']) for u in units):
            problems.append(f'leg 9 seq {r["seq"]} is a pull without a unit row')
    for u in units:
        if (int(u['leg']), int(u['seq'])) not in rows:
            problems.append(f'unit row leg {u["leg"]} seq {u["seq"]} stands on no step')
    # leg 11: every chest stand (a move row directly before a loot of a chest) is within ZF_STAND_MAX_YD of its chest, so
    # a stand plus the 3 yd arrival stays inside the 5 yd loot reach.
    chests = sorted(k for k, r in rows.items() if k[0] == 11 and r['kind'] == 'loot' and str(r['entry']) == '128403')
    if not chests:
        problems.append('leg 11 has no chest loot rows')
    for _, seq in chests:
        stand, loot = rows.get((11, seq - 1)), rows[(11, seq)]
        if stand is None or stand['kind'] != 'move':
            problems.append(f'leg 11 seq {seq} loots a chest with no move before it as its stand')
            continue
        d = math.dist(zf_xyz(stand)[:2], zf_xyz(loot)[:2])
        if d > ZF_STAND_MAX_YD:
            problems.append(f'leg 11 seq {seq - 1} stand is {d:.2f} yd from its chest (seq {seq}), over {ZF_STAND_MAX_YD:.1f} yd: '
                            f'with the {ZF_ARRIVE_YD:.0f} yd arrival the lead bot may stand {d + ZF_ARRIVE_YD:.1f} yd away '
                            f'(reach {ZF_USE_REACH_YD:.0f})')
    first = rows.get((11, 9))
    if first is None or first['kind'] != 'loot':
        problems.append('leg 11 seq 9 is not the loot of the first chest')
    else:
        spawns = [(float(p[2]), float(p[3])) for p in
                  (l.split('\t') for l in open(os.path.join(ROOT, 'data', 'plans', 'spawns-map209.tsv'))
                   if l and l[0].isdigit()) if p[1] == str(first['entry'])]
        if not any(math.dist(sp, zf_xyz(first)[:2]) < 0.5 for sp in spawns):
            problems.append('the first chest row is not on a spawn of entry %s' % first['entry'])
    return problems


# TBF #946: the rooted Constrictor Vines 12220 of Maraudon (orange) legs 1 and 2. Live run 8 (2026-12-06) wiped at leg 1 seq 6: the
# old 'path' moves seq 6-11 walked through the room of groups 0-3 (three vines, a lasher, two sisters, three vines) before any of them
# was pulled; leg 1's group 4 pull (a ledge the room does not reach: 265 yd round by the north on the navmesh) dragged the party past
# groups 6, 8 and 5 and was skipped; leg 2 walked past six packs no row named. The fix migration rewrites legs 1 and 2.
MARAUDON_VINES_FIX = '2026_12_06_03_tortoisebots_plan_maraudon_orange_vines_fix.sql'
VINE_ENTRY = 12220
VINE_AREA_ENTRIES = (12220, 12219, 11794)   # the rooted vines and the lashers and sisters that stand among them
VINE_WAKE_YD = 22.0      # 20 yd plus the levels a level-48 creature stands above a level-46 party
VINE_OTHER_YD = 25.0     # a vines stand keeps every other living vine this far (a margin over the wake ring)
VINE_STAND_REACH_YD = 22.0   # a vines stand is this close or closer to its own nearest vine (the pull is the short walk in)
# Leg 1's packs that the room does not reach on the navmesh (groups 4 and 5 of the old leg 1): their rows belong to leg 2.
MARAUDON_LEDGE_PACKS = {'pull junction vines': [(917.681, -187.961, -57.216), (917.864, -180.282, -58.188), (914.232, -184.988, -57.448)],
                        'pull corridor vines': [(921.857, -118.687, -61.972), (918.709, -112.563, -61.843), (912.510, -114.300, -61.739)]}
# The leg 2 packs no row named before (map 349 spawns), each a pull of its own now.
MARAUDON_LEG2_NEW_PACKS = {
    'pull west ledge vines': [(12220, 893.471, -192.021, -52.512), (12220, 897.214, -194.957, -52.388),
                              (12220, 899.508, -188.356, -52.774), (12219, 899.922, -200.105, -52.380)],
    'pull south vines': [(12220, 874.738, -231.428, -53.426), (12220, 877.289, -225.444, -54.182), (12220, 881.613, -230.559, -52.911)],
    'pull south lashers': [(12219, 846.405, -234.797, -55.187), (12219, 852.392, -234.648, -54.556)],
    'pull south-west vines': [(12220, 854.713, -248.638, -54.045), (12220, 859.506, -250.136, -52.666), (12220, 860.817, -245.711, -53.056)],
    # Round 2: the packs past 853.3 -234.7 (live run 8's pause at run step 97).
    'pull slimes upper': [(12221, 812.719, -248.653, -60.653), (12221, 804.193, -250.795, -60.771), (12221, 809.469, -257.054, -60.348),
                          (12221, 816.726, -256.266, -60.382)],
    'pull slimes ramp': [(12221, 783.170, -211.836, -64.939), (12221, 781.240, -216.589, -64.716), (12221, 786.946, -216.828, -64.956),
                         (12221, 775.214, -216.535, -64.519), (12221, 779.549, -222.393, -64.724)],
    'pull 12224 below the ramp': [(12224, 804.199, -200.599, -77.066)],
    'pull sisters west': [(11794, 793.148, -160.879, -74.382), (11794, 797.136, -163.280, -74.783)],
    'pull slimes lower': [(12221, 830.777, -197.865, -74.758), (12221, 833.022, -205.855, -74.772), (12221, 837.412, -199.512, -75.097),
                          (12221, 840.053, -208.914, -75.575), (12221, 844.032, -203.739, -76.285)],
    'pull 12223 north': [(12223, 840.592, -174.882, -88.258)],
    'pull sisters north': [(11794, 874.341, -156.527, -87.196), (11794, 872.477, -156.565, -87.236)],
    'pull slime pair west': [(12221, 765.684, -184.129, -58.438), (12221, 763.298, -187.649, -59.705)],
    'pull slime pair lower': [(12221, 822.136, -234.405, -74.588), (12221, 817.915, -237.508, -74.518)],
    # Round 10 (live run 11): the packs along the walk that replaced the 218 yd hop to 787.7 30.7.
    'pull 12224 corridor': [(12224, 840.875, -148.738, -88.258)],
    'pull 12223 corridor': [(12223, 848.979, -113.375, -88.593)],
    'pull slimes east': [(12221, 868.948, -133.920, -86.981), (12221, 874.018, -131.800, -86.953), (12221, 869.645, -128.893, -87.011),
                         (12221, 873.275, -123.897, -87.119)],
    'pull 12223 west': [(12223, 831.267, -94.131, -88.684)],
    'pull 12224 north': [(12224, 812.635, -37.274, -88.198)],
    'pull slimes north': [(12221, 830.388, -19.798, -86.895), (12221, 834.564, -12.957, -87.003), (12221, 840.889, -19.009, -87.038),
                          (12221, 839.266, -8.152, -87.132), (12221, 846.466, -14.158, -86.658)],
    # Live run 15: the packs beside the approach walk before group 14 (2026_12_08_03).
    'pull group 14 patrol': [(12223, 756.757, -82.444, -57.381), (12237, 756.757, -82.444, -57.381)],
    'pull sludges approach': [(12222, 771.625, -140.803, -56.28), (12222, 777.343, -136.791, -56.04), (12222, 778.732, -145.498, -55.999), (12222, 783.546, -140.058, -56.001)],
    'pull tricksters approach': [(11791, 739.91, -122.194, -56.565), (11791, 742.923, -127.961, -56.251), (12216, 736.766, -114.996, -56.439), (12216, 747.838, -121.34, -56.499), (12217, 750.224, -129.533, -56.323)],
    'pull 12223 approach': [(12223, 765.097, -112.538, -57.417)],
    'pull 12223 west approach': [(12223, 699.16, -89.086, -57.5)],
    'pull sludges west approach': [(12222, 664.059, -109.324, -56.269), (12222, 669.841, -110.025, -56.069), (12222, 676.169, -110.746, -55.962)],
}
# The patrollers' own pulls (leg, leader, member or None, lap): each is followed by a wait_clear that binds its spawns (a pull row
# alone is done once a unit walks 40 yd off, and a 'patrol' unit row never holds a pull). The larva is leg 0's (2026_12_06_04).
MARAUDON_PATROL_PULLS = {'pull larva patroller': (0, 20054127, None, 800541270),
                         'pull dryad pair': (0, 20054129, 20054128, 800541290),
                         'pull sisters north': (2, 20054566, 20054567, 800545660),
                         'pull group 14 patrol': (2, 20054652, 20301710, 800546520),
                         'pull slime pair west': (2, 20054580, 20054573, 800545800),
                         'pull slime pair lower': (2, 20054336, 20054341, 800543360)}
# Live runs 11 and 15: the north sisters (formation 20054566, lap 800545660) never came within 60 yd of their spawn in 450-840 s,
# and both runs met them on the lap's north half. Their pull is a stand pull from the 12224 north stand with a wait
# (2026_12_08_04); leg 2's rows BEFORE that pull walk the corridor their lap runs through (it is the only way north), so their lap
# is no wake check of those rows alone. Every later row is checked against it (they are dead after their pull's wait).
MARAUDON_LAP_LEFT = {20054566, 20054567}
# Group 14's patrol (12223 20054652) was a 'patrol' unit row of group 14's pull; 2026_12_08_04 pulls it first, by its own row.
MARAUDON_MOVED_PATROL_ROWS = {(12223, 756.757, -82.444)}
MARAUDON_LARVA_FIX = '2026_12_06_04_tortoisebots_plan_maraudon_orange_larva_patrol.sql'
MARAUDON_LEG0_FIX = '2026_12_06_05_tortoisebots_plan_maraudon_orange_leg0_live9.sql'
MARAUDON_LARVA_FIRST = '2026_12_07_01_tortoisebots_plan_maraudon_orange_larva_first.sql'
MARAUDON_LEG2_LIVE11 = '2026_12_07_02_tortoisebots_plan_maraudon_orange_leg2_live11.sql'
MARAUDON_LEG2_LIVE13 = '2026_12_08_01_tortoisebots_plan_maraudon_orange_leg2_live13.sql'
MARAUDON_LEG2_LIVE14 = '2026_12_08_02_tortoisebots_plan_maraudon_orange_leg2_live14.sql'
MARAUDON_LEG2_LIVE15 = '2026_12_08_03_tortoisebots_plan_maraudon_orange_leg2_live15.sql'
MARAUDON_LEG2_REVIEW18 = '2026_12_08_04_tortoisebots_plan_maraudon_orange_leg2_review18.sql'
MARAUDON_LEG2_LIVE17 = '2026_12_08_05_tortoisebots_plan_maraudon_orange_leg2_live17.sql'
# Live run 14: the slimes ramp (five slimes, one formation) as a stand pull from the upper floor, the stand within a tank's shot
# of the nearest slime and clear of the Cavern Shambler below the ramp.
SLIMES_RAMP_SHOT = 30.0
SLIMES_RAMP_MIN = 22.0
SLIMES_RAMP_SHAMBLER = (804.2, -200.6, -77.1)
SLIMES_RAMP_SHAMBLER_CLEAR = 35.0
# Live run 17: the stand keeps this far from the lower slime pair's lap (800543360; it was 22.8 yd, 12 yd lower).
SLIMES_RAMP_LOWER_LAP = 800543360
SLIMES_RAMP_LOWER_CLEAR = 25.0
# Live run 14 started at leg 2 and its arrival woke leg 1's groups 8 and 9: every live pack within this of leg 2's first point is a
# pack of a leg 0/1 pull row (a run from step 0 has killed it by then; a start at leg 2 has not).
LEG2_START_CLEAR_YD = 30.0
# Live run 13: the south vines wiped the party when the tank walked round them into the south-west vines' ring. Their pull is a
# stand pull from a stand out of the vines' ring (SOUTH_VINES_RING) and in a hunter's reach of all three (SOUTH_VINES_SHOT), with
# the rest on it, and the stand stays SOUTH_VINES_SW_CLEAR from the south-west vines.
SOUTH_VINES_RING = 24.0
SOUTH_VINES_SHOT = 35.0
SOUTH_VINES_SW_CLEAR = 30.0
# Patrol pulls that are stand pulls from a stand by their lap, and the laps their wait must outlast (others: 2).
STAND_PULL_PATROLS = ('pull larva patroller', 'pull dryad pair', 'pull sisters north', 'pull group 14 patrol')
MIN_WAIT_LAPS = {}
# A patrol pull whose stand and wait stand farther than SISTER_LAP_REACH_YD from its lap's nodes (in shot of a node, and kept off
# the static packs beside its lap): group 14's patrol is shot from the approach walk, 24 yd from its lap.
PATROL_LAP_REACH = {'pull group 14 patrol': 25.0}
LARVA_PATH = 800541270
STAND_PULL_CLEAR_YD = 40.0     # kStandPullClearYd: a stand pull waits while another waypoint patrol is this near the tank ...
STAND_PULL_PATH_CLEAR_YD = 30.0  # kStandPullPathClearYd: ... or this near the way its unit runs to the tank
LARVA_CLEAR_OF_LAP_YD = 20.0   # a pull before the larva's keeps its stand and pack farther than this from the larva's lap
LARVA_WAIT_LAPS = 2.4     # the larva's wait outlasts 2.4 of its 617 yd laps (the loader's 600 s ceiling): at its timeout with the larva alive the run pauses
# Live run 9's step 11: group 6's pull drew group 11 (two sludges each, 12.9 yd apart). Both are stand pulls (flag 8192: the tank
# pulls from the stand with its ranged weapon, the party stays there): the stand is in shot of its own pack and keeps every
# other living pack SLUDGE_CLEAR_YD away (the 20 yd aggro ring of a level 45-46 sludge against a level 46 party, plus 3 yd).
SLUDGE_STAND_PULLS = ('pull group 6', 'pull group 11')
STAND_PULL_FLAG = 8192
STAND_SHOT_YD = 30.0      # a tank's ranged pull reaches this far
SLUDGE_CLEAR_YD = 23.0
# The neck: the cave's only navmesh portal to the west shore is the edge 924.3 -254.9 to 935.5 -249.9 (map 349 tiles); its
# corner 924.3 -254.9 is the farthest walkable point from group 10's vines (level 45-46: a 20 yd ring), 23.06 yd. A leg 0 move
# pins the walk to it, and no leg 0 row or straight hop comes nearer group 10 than NECK_CLEAR_YD (the ring plus 3 yd).
NECK_CORNER = (924.3, -254.9)
GROUP10_VINES = [(932.047, -233.181, -46.456), (936.385, -232.656, -46.477), (938.847, -227.259, -46.473)]
NECK_CLEAR_YD = 23.0
FIGHT_FORWARD_YD = 30.0   # kFightForwardYd: fight forward pulls a pack this near the tank after a won fight ...
FIGHT_FORWARD_MOVES = 4   # ... past at most this many plain moves (kFightForwardMoves)
FIGHT_DRIFT_YD = 25.0     # how far a fight carries the tank from its pull's point (live run 8: 21 yd from a stand, plus margin)
# The wake check covers legs 1 and 2 up to this leg 2 move (the last one before the 218 yd hop to 787.7 30.7).
MARAUDON_LEG2_CHECK_END = (679.2, 38.133)
VINE_STOREY_YD = 8.0     # a spawn more than this far above or below a point is on another storey (kStandClearOtherStoreyYd)
# The leg 1 sisters (pull group 2): a patrol pair on path 800543270. Their pull is followed by a wait_clear at its stand.
SISTER_PATH = '800543270'
SISTER_SPAWNS = [(11794, 944.408, -156.740, -60.195), (11794, 942.819, -155.982, -60.305)]
SISTER_WALK_YDS = 2.5    # a patroller's walk speed (yd/s): the wait outlasts two laps at it
SISTER_LAP_REACH_YD = 15.0   # the wait's spot is this close to a node of the lap (inside the pair's wake ring)
# Spawns a move may pass inside the wake ring, with the live evidence that they stay asleep: two of the three vines west of the
# junction (894.6 -63.7 and 890.9 -68.5; their pack's third vine and its lasher stand farther off) are 16.9 / 17.4 yd from leg 2's
# old point 906.9 -75.2, which live runs 1 and 8 walked (run step 81 of run 8) with no fight (the junction's wall: no sight line);
# a pull would add a four-elite fight the runs never had.
MARAUDON_WAKE_EXEMPT = {20054463: (2, (906.933, -75.2)), 20054464: (2, (906.933, -75.2))}
# Formation followers of map 349's patrollers on the way (creature_formations of the test server's world DB, read 2026-12-06:
# leader -> member, groupAI 515): a follower walks its leader's lap.
MARAUDON_FORMATIONS = {20054128: 20054129, 20054326: 20054327, 20054567: 20054566, 20054573: 20054580, 20054341: 20054336}
# The patrol unit rows of the new leg 2 pulls: none (a patrol row never holds its pull; the pairs have pulls and waits of their own).
MARAUDON_LEG2_PATROLS = {}
# Spawns that never fight the party (creature_template.faction of the test server's world DB: 35 friendly spirits, 188 critters):
# Snake (190), Roach, School of Fish, Zaetar's Spirit, Spirit of Maraudos, Spirit of Veng (whose lap crosses the whole wing), Frog,
# Celebras the Redeemed.
MARAUDON_NOT_HOSTILE = {2914, 4076, 6145, 12238, 12242, 12243, 13321, 13716}
LEDGE_CLEAR_YD = 25.0    # group 3's stand and the tank's engage point keep group 4 (the ledge) this far
# The old leg 1 path points through the room (seq 6-11 of 2026_12_03_98): none of them may come back before the room is cleared.
MARAUDON_ROOM_PATH = [(947.200, -170.667), (944.000, -168.267), (944.000, -164.267), (945.333, -161.600), (959.562, -156.865)]


def _replay_maraudon_orange(files):
    """The maraudon_orange step and unit rows after the given migrations in order: ({(leg, seq): step}, [unit])."""
    scols = ['plan', 'leg', 'seq', 'kind', 'entry', 'x', 'y', 'z', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'comment']
    ucols = ['plan', 'leg', 'seq', 'idx', 'entry', 'x', 'y', 'z', 'role', 'comment']
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_plan (plan TEXT, map INTEGER, cc_priority TEXT, cc_always TEXT, kill_first TEXT,'
                         ' source TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_leg (plan TEXT, leg INTEGER, name TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_leg_need (plan TEXT, leg INTEGER, name TEXT, how TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_step (' + ', '.join(scols) + ');'
                         'CREATE TABLE ai_dungeon_step_unit (' + ', '.join(ucols) + ');')
        for path in files:
            sql = open(path, encoding='utf-8').read().replace('START TRANSACTION;', 'BEGIN;')
            # The boss names table (MySQL's ON DUPLICATE KEY UPDATE) is not a step or unit row: left out of the replay.
            sql = re.sub(r"(DELETE FROM|INSERT INTO) `ai_dungeon_boss`.*?;\n", '', sql, flags=re.S)
            db.executescript(sql)
        steps = {}
        for r in db.execute("SELECT %s FROM ai_dungeon_step WHERE plan = 'maraudon_orange'" % ','.join(scols)):
            s = dict(zip(scols, r))
            steps[(int(s['leg']), int(s['seq']))] = s
        units = [dict(zip(ucols, r)) for r in db.execute("SELECT %s FROM ai_dungeon_step_unit WHERE plan = 'maraudon_orange'"
                                                         % ','.join(ucols))]
        legs = db.execute("SELECT COUNT(*) FROM ai_dungeon_leg WHERE plan = 'maraudon_orange'").fetchone()[0]
    return steps, units, legs


def _maraudon_vines_errors(steps, units):
    """The wake rule on legs 1 and 2 (up to MARAUDON_LEG2_CHECK_END): every move point and every straight hop into it stays
    VINE_WAKE_YD or more from every creature spawn of map 349 that no earlier pull or boss row of the run killed (a spawn on
    another storey, more than VINE_STOREY_YD above or below, aside); a 'pull stand' may stand closer to the packs of the pulls
    right after it only (the first, and the mobile packs pulled from the same stand after it), is VINE_STAND_REACH_YD or less
    from its own vines and keeps every other living vine VINE_OTHER_YD away; every pull's radius holds its own pack units and no
    other row's of its leg."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    key = lambda e, x, y: (int(e), round(float(x), 1), round(float(y), 1))
    order = sorted(steps)
    index = {k: i for i, k in enumerate(order)}
    by_step = {}
    for u in units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    ends = [k for k in order if k[0] == 2 and steps[k]['kind'] == 'move' and
            math.dist(pos(steps[k])[:2], MARAUDON_LEG2_CHECK_END) < 0.01]
    if not ends:
        return [f'no leg 2 move at {MARAUDON_LEG2_CHECK_END}']
    end = index[ends[0]]
    spawns, paths = P.read_spawns(349)
    by_guid = {sp['guid']: sp for sp in spawns}
    sis = [k[1] for k in order if k[0] == 2 and str(steps[k]['comment']) == 'pull sisters north']
    sisters_pull_seq = sis[0] if sis else 0

    def lap_of(path_id):
        # Every yard of a waypoint lap (the nodes in order, closed back to the first).
        nodes = paths.get(path_id, [])
        out = []
        for i in range(len(nodes)):
            a_, b_ = nodes[i], nodes[(i + 1) % len(nodes)]
            n_ = max(1, math.ceil(math.dist(a_, b_)))
            out += [tuple(a_[c] + (b_[c] - a_[c]) * j / n_ for c in range(3)) for j in range(n_)]
        return out
    laps = {pid: lap_of(pid) for pid in paths}

    def walk_of(sp):
        # The points a spawn stands on: its spawn, and every yard of its lap (a formation follower walks its leader's).
        leader = by_guid.get(MARAUDON_FORMATIONS.get(sp['guid'], 0))
        pid = sp['path'] or (leader['path'] if leader else 0)
        return [(sp['x'], sp['y'], sp['z'])] + laps.get(pid, [])

    def near(points, pts):
        best = 99.0
        for q in points:
            for p_ in pts:
                if abs(q[2] - p_[2]) <= VINE_STOREY_YD:
                    d_ = math.dist(q, p_)
                    if d_ < best:
                        best = d_
        return best
    spawn_guid = {key(sp['entry'], sp['x'], sp['y']): sp['guid'] for sp in spawns}
    # Leg 0 is checked from group 16's pull on (the rows before it are the #929 migration's, with its own test; from there on every
    # lap of leg 0 is bound or dead).
    lw = [k for k in order if k[0] == 0 and str(steps[k]['comment']) == 'pull group 16']
    leg0_from = lw[0][1] if lw else None
    dead = set()
    prev = None
    last_pull = None
    for k in order:
        if index[k] > end:
            break
        s = steps[k]
        i = index[k]
        if s['kind'] in ('pull', 'boss'):
            if k[0] in (1, 2):
                own = by_step.get(k, [])
                if s['kind'] == 'pull' and not own:
                    errors.append(f'leg {k[0]} seq {k[1]} is a pull without unit rows')
                for u in own:
                    if u['role'] != 'patrol' and math.dist(pos(s), pos(u)) > float(s['radius']):
                        errors.append(f'leg {k[0]} seq {k[1]} ({s["comment"]}): unit {u["entry"]} lies outside the radius')
                for q, us in by_step.items():
                    if q != k and q[0] == k[0]:
                        for u in us:
                            if u['role'] != 'patrol' and math.dist(pos(s), pos(u)) <= float(s['radius']):
                                errors.append(f'leg {k[0]} seq {k[1]} ({s["comment"]}): a unit of seq {q[1]} stands inside its radius')
            # A pull kills its pack rows; a unit that walks a lap (its own waypoint path or its formation leader's) may be 40 yd off
            # when the row ends, so it dies only by the wait_clear after its pull, and a 'patrol' row never holds a pull at all.
            for u in by_step.get(k, []):
                g = spawn_guid.get(key(u['entry'], u['x'], u['y']))
                walks = g is not None and (by_guid[g]['path'] or g in MARAUDON_FORMATIONS)
                if u['role'] != 'patrol' and not walks:
                    dead.add(key(u['entry'], u['x'], u['y']))
            last_pull = k
            continue
        if s['kind'] == 'wait_clear':
            # The host's wait binds the pack rows of the pull row right before it by spawn id (WaitClearSpawnHolds: not a 'patrol' row).
            if last_pull is not None and index[last_pull] == i - 1:
                dead |= {key(u['entry'], u['x'], u['y']) for u in by_step.get(last_pull, []) if u['role'] != 'patrol'}
            continue
        if (k[0] not in (1, 2) and not (k[0] == 0 and leg0_from is not None and k[1] >= leg0_from)) or s['kind'] not in ('move', 'move_direct', 'move_hop_exact'):
            continue
        stand = str(s['comment']) == 'pull stand'
        own = []
        if stand:
            j = i + 1
            while j < len(order) and steps[order[j]]['kind'] == 'rest':
                j += 1  # the full rest at the stand (fight forward's stop) comes before its pulls
            while j < len(order) and steps[order[j]]['kind'] in ('pull', 'rest'):
                if steps[order[j]]['kind'] == 'rest':
                    j += 1  # a full rest between two pulls of one stand
                    continue
                if own and any(int(u['entry']) == VINE_ENTRY for u in by_step.get(order[j], [])):
                    break
                own.append(order[j])
                j += 1
        own_keys = {key(u['entry'], u['x'], u['y']) for q in own for u in by_step.get(q, [])}
        live = [sp for sp in spawns if key(sp['entry'], sp['x'], sp['y']) not in dead | own_keys and
                sp['entry'] not in MARAUDON_NOT_HOSTILE and
                not (k[0] == 2 and sp['guid'] in MARAUDON_LAP_LEFT and k[1] < sisters_pull_seq)]
        here = pos(s)
        for sp in live:
            ex = MARAUDON_WAKE_EXEMPT.get(sp['guid'])
            if ex and ex[0] == k[0] and math.dist(here[:2], ex[1]) < 0.01:
                continue
            d = near([here], walk_of(sp))
            if d >= 99.0:
                continue
            want = VINE_OTHER_YD if stand and int(sp['entry']) == VINE_ENTRY else VINE_WAKE_YD
            if d < want:
                errors.append(f'leg {k[0]} seq {k[1]} ({s["comment"]} {s["x"]} {s["y"]}) is {d:.1f} yd from the living '
                              f'{sp["entry"]} spawn {sp["guid"]}{" or its patrol lap" if len(walk_of(sp)) > 1 else ""} '
                              f'(want {want:.0f} or more)')
        if stand and own:
            vines = [u for u in by_step.get(own[0], []) if int(u['entry']) == VINE_ENTRY and u['role'] != 'patrol']
            # A stand pull (live run 13: the south vines) is shot from its stand: no short walk in is wanted.
            if vines and not int(steps[own[0]]['flags']) & STAND_PULL_FLAG and \
                    min(math.dist(here, pos(u)) for u in vines) > VINE_STAND_REACH_YD:
                errors.append(f'leg {k[0]} seq {k[1]}: the pull stand is over {VINE_STAND_REACH_YD:.0f} yd from its vines')
        if prev is not None and prev[0] == k[0]:
            a = pos(steps[prev])
            n = max(1, math.ceil(math.dist(a, here)))
            for sp in live:
                p = (sp['x'], sp['y'], sp['z'])
                ex = MARAUDON_WAKE_EXEMPT.get(sp['guid'])
                if ex and ex[0] == k[0] and (math.dist(here[:2], ex[1]) < 0.01 or math.dist(a[:2], ex[1]) < 0.01):
                    continue  # the hops into and out of the exempt point (the rest of each hop is checked at its other end)
                samples = [tuple(a[c] + (here[c] - a[c]) * t_ / n for c in range(3)) for t_ in range(n + 1)]
                d = near(samples, walk_of(sp))
                if d < VINE_WAKE_YD:
                    errors.append(f'the hop leg {k[0]} seq {prev[1]} -> {k[1]} passes {d:.1f} yd from the living {sp["entry"]} '
                                  f'spawn {sp["guid"]}')
                    break
        prev = k
    return errors


def _maraudon_sisters_errors(steps, units):
    """The leg 1 sisters: 'pull group 2' (both sister spawns) comes right after a pull stand and right before a wait_clear at
    that stand's point; the wait's radius holds both sister spawns and no other living spawn of its storey that is not killed
    before it, its timeout outlasts two laps of the patroller's path at SISTER_WALK_YDS, and its spot is SISTER_LAP_REACH_YD or
    less from a node of the lap. Group 3's stand and the tank's engage point (7 yd short of its nearest vine) keep group 4
    LEDGE_CLEAR_YD away, and group 3 is pulled before any row that walks into the room."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    leg1 = {k[1]: s for k, s in steps.items() if k[0] == 1}
    by1 = {}
    for u in units:
        if int(u['leg']) == 1:
            by1.setdefault(int(u['seq']), []).append(u)
    q = [seq for seq, s in leg1.items() if str(s['comment']) == 'pull group 2']
    if len(q) != 1:
        return [f'{len(q)} leg 1 rows named pull group 2']
    q = q[0]
    got = sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3)) for u in by1.get(q, []))
    if got != sorted(SISTER_SPAWNS):
        errors.append(f'pull group 2 units {got}')
    b = q - 1
    while b > 0 and (leg1.get(b, {}).get('kind') == 'rest' or (leg1.get(b, {}).get('kind') == 'pull' and
                                                               all(int(u['entry']) != VINE_ENTRY for u in by1.get(b, [])))):
        b -= 1  # mobile pulls from the same stand (the lasher) and the stand's full rest may come between
    stand, wait = leg1.get(b), leg1.get(q + 1)
    if not stand or stand['kind'] != 'move' or str(stand['comment']) != 'pull stand':
        errors.append('pull group 2 has no pull stand right before it')
        return errors
    if not wait or wait['kind'] != 'wait_clear' or math.dist(pos(wait), pos(stand)) > 0.05:
        errors.append('pull group 2 is not followed by a wait_clear at its stand (a pull row is done without units 40 yd off)')
        return errors
    r = float(wait['radius'])
    for sp in SISTER_SPAWNS:
        if math.dist(pos(wait)[:2], sp[1:3]) > r:
            errors.append(f'the sister spawn {sp[1:3]} is outside the wait radius {r}')
    dead = set()
    for k in sorted(steps):
        if k == (1, q):
            break
        if steps[k]['kind'] in ('pull', 'boss'):
            dead |= {(int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1))
                     for u in units if (int(u['leg']), int(u['seq'])) == k}
    spawns, _ = P.read_spawns(349)
    sisters = {(e, round(x, 1), round(y, 1)) for e, x, y, _ in SISTER_SPAWNS}
    for sp in spawns:
        k = (int(sp['entry']), round(sp['x'], 1), round(sp['y'], 1))
        if k in dead or k in sisters or abs(sp['z'] - pos(wait)[2]) > VINE_STOREY_YD:
            continue
        if math.dist(pos(wait)[:2], (sp['x'], sp['y'])) <= r:
            errors.append(f'the wait radius holds the living {sp["entry"]} spawn {sp["guid"]} (it would wait for it too)')
    path = os.path.join(ROOT, 'data', 'plans', 'paths-map349.tsv')
    nodes = [tuple(float(c) for c in ln.split('\t')[2:5]) for ln in open(path, encoding='utf-8')
             if ln.split('\t')[0] == SISTER_PATH]
    if not nodes:
        errors.append(f'path {SISTER_PATH} is gone')
    else:
        lap = sum(math.dist(nodes[i], nodes[(i + 1) % len(nodes)]) for i in range(len(nodes)))
        if int(wait['timeout_s']) < 2 * lap / SISTER_WALK_YDS:
            errors.append(f'the wait times out after {wait["timeout_s"]} s, under two laps ({2 * lap / SISTER_WALK_YDS:.0f} s)')
        near = min(math.dist(pos(wait), n) for n in nodes)
        if near > SISTER_LAP_REACH_YD:
            errors.append(f'the wait spot is {near:.1f} yd from the sisters\' lap (want {SISTER_LAP_REACH_YD:.0f} or less)')
    # Group 3's fight and the ledge (group 4).
    q3 = [seq for seq, s in leg1.items() if str(s['comment']) == 'pull group 3']
    if len(q3) != 1:
        return errors + ['no single pull group 3 row']
    q3 = q3[0]
    if q3 > q:
        errors.append('group 3 is not pulled before the sisters')
    s3 = leg1.get(q3 - 1)
    vines = [pos(u) for u in by1.get(q3, [])]
    ledge = MARAUDON_LEDGE_PACKS['pull junction vines']
    if not s3 or str(s3['comment']) != 'pull stand' or not vines:
        errors.append('pull group 3 has no pull stand right before it')
    else:
        a = pos(s3)
        target = min(vines, key=lambda v: math.dist(a, v))
        span = math.dist(a, target)
        engage = tuple(target[c] + (a[c] - target[c]) * min(1.0, GROUP14_ENGAGE_YD / span) for c in range(3))
        for label, pt in (('stand', a), ('engage point', engage)):
            d = min(math.dist(pt, g) for g in ledge)
            if d <= LEDGE_CLEAR_YD:
                errors.append(f'group 3\'s {label} {pt[0]:.1f} {pt[1]:.1f} is {d:.1f} yd from group 4 (want over {LEDGE_CLEAR_YD:.0f})')
    return errors


def _maraudon_north_sisters_errors(steps, units):
    """The patrollers' own pulls (MARAUDON_PATROL_PULLS: leg 0's larva, leg 2's sisters north and two slime pairs): each pull names
    its spawns as pack rows (and no step names them as anything else) and is followed by a wait_clear (it binds that pull's pack
    rows by spawn id), whose spot is SISTER_LAP_REACH_YD or less from the lap, whose radius holds no other living spawn (the host
    counts every hostile in it in 2D, any height) and whose timeout outlasts two laps at SISTER_WALK_YDS."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    spawns, paths = P.read_spawns(349)
    by_guid = {sp['guid']: sp for sp in spawns}
    for name, (leg, leader, member, pid) in MARAUDON_PATROL_PULLS.items():
        rows = {k[1]: s for k, s in steps.items() if k[0] == leg}
        q = [seq for seq, s in rows.items() if str(s['comment']) == name]
        if len(q) != 1:
            errors.append(f'{len(q)} leg {leg} rows named {name}')
            continue
        q = q[0]
        own = [g for g in (leader, member) if g]
        keys = {(int(by_guid[g]['entry']), round(by_guid[g]['x'], 3), round(by_guid[g]['y'], 3)) for g in own}
        mine = sorted((u['role'], int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3))
                      for u in units if (int(u['leg']), int(u['seq'])) == (leg, q))
        if mine != sorted(('pack',) + k for k in keys):
            errors.append(f'{name}: unit rows {mine} (want its spawns as pack rows: a patrol row never holds a pull)')
        for u in units:
            k = (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3))
            if k in keys and (int(u['leg']), int(u['seq'])) != (leg, q):
                errors.append(f'{name}: its spawn {k} is also a {u["role"]} row of leg {u["leg"]} seq {u["seq"]} (one row binds one spawn)')
        wait = rows.get(q + 1)
        if not wait or wait['kind'] != 'wait_clear':
            errors.append(f'{name} is not followed by a wait_clear (a pull row is done without units 40 yd off)')
            continue
        nodes = paths.get(pid, [])
        if not nodes:
            errors.append(f'path {pid} is gone')
            continue
        lap = sum(math.dist(nodes[i], nodes[(i + 1) % len(nodes)]) for i in range(len(nodes)))
        laps = LARVA_WAIT_LAPS if leg == 0 else MIN_WAIT_LAPS.get(name, 2)
        if name in STAND_PULL_PATROLS:
            st = rows.get(q - 1)
            if not int(steps[(leg, q)]['flags']) & STAND_PULL_FLAG:
                errors.append(f'{name} is no stand pull (its patrol may be far off when the row comes up: the row ends without it)')
            if not st or st['kind'] != 'move' or str(st['comment']) != 'pull stand' or \
                    min(math.dist(pos(st), n) for n in nodes) > PATROL_LAP_REACH.get(name, SISTER_LAP_REACH_YD):
                errors.append(f'{name} has no pull stand by its lap right before it')
        if int(wait['timeout_s']) < laps * lap / SISTER_WALK_YDS:
            errors.append(f'{name}: the wait times out after {wait["timeout_s"]} s, under {laps} laps ({laps * lap / SISTER_WALK_YDS:.0f} s)')
        reach = min(math.dist(pos(wait), n) for n in nodes)
        if reach > PATROL_LAP_REACH.get(name, SISTER_LAP_REACH_YD):
            errors.append(f'{name}: the wait spot is {reach:.1f} yd from the lap (want {SISTER_LAP_REACH_YD:.0f} or less)')
        dead = set()
        for k in sorted(steps):
            if k == (leg, q):
                break
            if steps[k]['kind'] in ('pull', 'boss'):
                dead |= {(int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1))
                         for u in units if (int(u['leg']), int(u['seq'])) == k and u['role'] != 'patrol'}
        for sp in spawns:
            k = (int(sp['entry']), round(sp['x'], 1), round(sp['y'], 1))
            if k in dead or sp['guid'] in own or sp['entry'] in MARAUDON_NOT_HOSTILE:
                continue
            if math.dist(pos(wait)[:2], (sp['x'], sp['y'])) <= float(wait['radius']):
                errors.append(f'{name}: the wait radius holds the living {sp["entry"]} spawn {sp["guid"]}')
    return errors


def _maraudon_fight_forward_errors(steps):
    """No pull stand of legs 1 and 2 may be left out by fight forward: after a won fight the run skips up to FIGHT_FORWARD_MOVES
    plain moves (no exact point) to a pull within FIGHT_FORWARD_YD of the tank (live run 9 left out the stand of the south vines
    after the west ledge fight and pulled them with an unrested party from the ledge). A stand whose pull is within
    FIGHT_FORWARD_YD + FIGHT_DRIFT_YD of the last pull or boss, with only plain moves between, needs a row that is no plain move
    (a full rest) between that pull and its own."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    for leg in (0, 1, 2):
        rows = sorted((k[1], s) for k, s in steps.items() if k[0] == leg)
        last = None
        between = []
        for seq, s in rows:
            if s['kind'] in ('pull', 'boss'):
                if last is not None and between and len(between) <= FIGHT_FORWARD_MOVES and \
                        all(b['kind'] == 'move' and not int(b['flags']) & 64 for b in between) and \
                        any(str(b['comment']) == 'pull stand' for b in between) and \
                        math.dist(pos(last[1]), pos(s)) <= FIGHT_FORWARD_YD + FIGHT_DRIFT_YD:
                    errors.append(f'leg {leg} seq {seq} ({s["comment"]}): fight forward from seq {last[0]} ({last[1]["comment"]}, '
                                  f'{math.dist(pos(last[1]), pos(s)):.1f} yd) may leave out its pull stand')
                last = (seq, s)
                between = []
            elif s['kind'] in ('move', 'move_direct', 'move_hop_exact'):
                between.append(s)
            else:
                last = None
                between = []
    return errors


def _maraudon_leg0_live9_errors(steps, units):
    """Live run 9's leg 0 wipes: groups 6 and 11 are stand pulls whose stand is in shot of the own pack and SLUDGE_CLEAR_YD from
    every other pack alive then; the walk across the neck is pinned to NECK_CORNER and keeps NECK_CLEAR_YD from group 10."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    leg0 = {k[1]: s for k, s in steps.items() if k[0] == 0}
    by0 = {}
    for u in units:
        if int(u['leg']) == 0:
            by0.setdefault(int(u['seq']), []).append(u)
    for name in SLUDGE_STAND_PULLS:
        q = [seq for seq, s in leg0.items() if str(s['comment']) == name]
        if len(q) != 1:
            errors.append(f'{len(q)} leg 0 rows named {name}')
            continue
        q = q[0]
        s = leg0[q]
        if not int(s['flags']) & STAND_PULL_FLAG:
            errors.append(f'{name} is no stand pull (flags {s["flags"]}): the tank walks in among the packs')
        stand = leg0.get(q - 1)
        if not stand or stand['kind'] != 'move' or str(stand['comment']) != 'pull stand':
            errors.append(f'{name}: the row right before it is not its pull stand')
            continue
        own = [pos(u) for u in by0.get(q, []) if u['role'] != 'patrol']
        if min(math.dist(pos(stand), p) for p in own) > STAND_SHOT_YD:
            errors.append(f'{name}: the stand is out of shot of its pack')
        for later, us in by0.items():
            if later > q:
                for u in us:
                    if u['role'] != 'patrol' and math.dist(pos(stand), pos(u)) < SLUDGE_CLEAR_YD:
                        errors.append(f'{name}: the stand is {math.dist(pos(stand), pos(u)):.1f} yd from a unit of seq {later} '
                                      f'({leg0[later]["comment"]}) (want {SLUDGE_CLEAR_YD:.0f} or more)')
    moves = [(seq, s) for seq, s in sorted(leg0.items()) if s['kind'] in ('move', 'move_direct', 'move_hop_exact')]
    if not any(math.dist(pos(s)[:2], NECK_CORNER) < 0.5 for _, s in moves):
        errors.append(f'no leg 0 move pins the walk to the neck corner {NECK_CORNER} (the run walks over it: a hop that skips it is '
                      'not the line the run walks)')
    for (qa, a), (qb, b) in zip(moves, moves[1:]):
        pa, pb = pos(a), pos(b)
        n = max(1, math.ceil(math.dist(pa, pb)))
        d = min(math.dist(tuple(pa[c] + (pb[c] - pa[c]) * i / n for c in range(3)), v) for i in range(n + 1) for v in GROUP10_VINES)
        if d < NECK_CLEAR_YD:
            errors.append(f'the leg 0 hop {qa} -> {qb} passes {d:.1f} yd from group 10 (want {NECK_CLEAR_YD:.0f} or more)')
    return errors


def _maraudon_larva_first_errors(steps, units):
    """Live run 10 met the larva patroller at step 28, before its own pull: no leg 0 pull before the larva's, but the one right
    before it (group 14's vines, whose spot the lap crosses), may have its stand or a pack unit within LARVA_CLEAR_OF_LAP_YD of
    any yard of the larva's lap; the larva's pull is a stand pull from a stand within SISTER_LAP_REACH_YD of the lap."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    _, paths = P.read_spawns(349)
    nodes = paths.get(LARVA_PATH, [])
    lap = []
    for a, b in zip(nodes, nodes[1:]):
        n = max(1, math.ceil(math.dist(a, b)))
        lap += [tuple(a[c] + (b[c] - a[c]) * i / n for c in range(3)) for i in range(n + 1)]
    leg0 = {k[1]: s for k, s in steps.items() if k[0] == 0}
    q = [seq for seq, s in leg0.items() if str(s['comment']) == 'pull larva patroller']
    if len(q) != 1 or not lap:
        return [f'{len(q)} larva pulls, lap of {len(nodes)} nodes']
    q = q[0]
    pulls = [seq for seq in sorted(leg0) if seq < q and leg0[seq]['kind'] in ('pull', 'boss')]
    by0 = {}
    for u in units:
        if int(u['leg']) == 0:
            by0.setdefault(int(u['seq']), []).append(u)
    near = lambda p: min(math.dist(p, x) for x in lap)
    for seq in pulls[:-1]:
        s = leg0[seq]
        # A stand pull is fought at its stand (the tank shoots the unit once it is in shot there): its stand counts, its pack's
        # spawn points do not (the dryad pair's lap ends by the larva's lap; it is shot on the west shore, 69 yd off).
        pts = [] if int(s['flags']) & STAND_PULL_FLAG else \
            [('pack unit', pos(u)) for u in by0.get(seq, []) if u['role'] != 'patrol']
        st = leg0.get(seq - 1)
        if st and st['kind'] == 'move' and str(st['comment']) == 'pull stand':
            pts.append(('stand', pos(st)))
        for label, p in pts:
            if near(p) <= LARVA_CLEAR_OF_LAP_YD:
                errors.append(f'leg 0 seq {seq} ({s["comment"]}) comes before the larva\'s pull (seq {q}) and its {label} '
                              f'{p[0]:.1f} {p[1]:.1f} is {near(p):.1f} yd from the larva\'s lap (want over {LARVA_CLEAR_OF_LAP_YD:.0f})')
    if not int(leg0[q]['flags']) & STAND_PULL_FLAG:
        errors.append('the larva pull is no stand pull (the tank would walk after it among the packs on its lap)')
    st = leg0.get(q - 1)
    if not st or st['kind'] != 'move' or str(st['comment']) != 'pull stand' or near(pos(st)) > SISTER_LAP_REACH_YD:
        errors.append('the larva pull has no pull stand by its lap right before it')
    return errors


def _maraudon_larva_gate_errors(steps, units, leg=0, comment='pull larva patroller', own=(20054127,), path=None, who='larva'):
    """A patrol's stand pull is not held by another patrol (PatrolStandPullGate): every hostile waypoint patroller (its own path,
    or the formation member of one) whose spawn or lap comes within STAND_PULL_CLEAR_YD of the stand (the row's `param` when
    set), or within STAND_PULL_PATH_CLEAR_YD of the way from a lap point of the pulled patrol in shot of the stand to the stand,
    is a pack row of an earlier pull of the leg that a wait_clear follows (dead by then). Defaults: the larva (leg 0)."""
    errors = []
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    spawns, paths = P.read_spawns(349)
    by_guid = {sp['guid']: sp for sp in spawns}
    rows = {k[1]: s for k, s in steps.items() if k[0] == leg}
    q = [seq for seq, s in rows.items() if str(s['comment']) == comment]
    if len(q) != 1 or rows.get(q[0] - 1, {}).get('kind') != 'move':
        return [f'no {who} stand pull to check']
    q = q[0]
    stand = pos(rows[q - 1])
    clear = float(rows[q]['param']) or STAND_PULL_CLEAR_YD
    lap = paths.get(path or LARVA_PATH, [])
    shot = [p for p in lap if math.dist(p[:2], stand[:2]) <= STAND_SHOT_YD]
    def seg_d(p, a, b):
        dx, dy = b[0] - a[0], b[1] - a[1]
        L2 = dx * dx + dy * dy
        t_ = 0.0 if not L2 else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / L2))
        return math.hypot(p[0] - a[0] - t_ * dx, p[1] - a[1] - t_ * dy)
    dead = set()
    for seq in sorted(rows):
        if seq >= q:
            break
        if rows[seq]['kind'] == 'pull' and rows.get(seq + 1, {}).get('kind') == 'wait_clear':
            dead |= {(int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3))
                     for u in units if (int(u['leg']), int(u['seq'])) == (leg, seq) and u['role'] != 'patrol'}
    for sp in spawns:
        leader = by_guid.get(MARAUDON_FORMATIONS.get(sp['guid'], 0))
        pid = sp['path'] or (leader['path'] if leader else 0)
        if not pid or sp['guid'] in own or sp['entry'] in MARAUDON_NOT_HOSTILE:
            continue
        walk = [(sp['x'], sp['y'], sp['z'])] + paths.get(pid, [])
        near_lead = min(math.dist(p[:2], stand[:2]) for p in walk) <= clear
        near_way = any(seg_d(p, a, stand) <= STAND_PULL_PATH_CLEAR_YD for p in walk for a in shot)
        if (near_lead or near_way) and (int(sp['entry']), round(sp['x'], 3), round(sp['y'], 3)) not in dead:
            errors.append(f'the {sp["entry"]} patrol {sp["guid"]} (path {pid}) is alive at the {who}\'s stand pull (seq {q}) and '
                          f'walks within its clearance: the gate would hold the pull for it')
    return errors


def _maraudon_own_stand_errors(steps, units, names=('pull slimes east',), ring=22.0):
    """Round 10 review: these pulls go out from a pull stand of their own right before them, and that stand's ring (20 yd plus the
    levels a level-47 slime stands above a level-46 party) holds none of the pulled pack: the party rests there unseen."""
    errors = []
    for (leg, q), s in steps.items():
        if str(s['comment']) not in names:
            continue
        st = steps.get((leg, q - 1))
        if not st or st['kind'] != 'move' or str(st['comment']) != 'pull stand':
            errors.append(f'leg {leg} {s["comment"]} (seq {q}) has no pull stand of its own right before it')
            continue
        own = [u for u in units if (int(u['leg']), int(u['seq'])) == (leg, q)]
        near = min(math.dist((float(st['x']), float(st['y'])), (float(u['x']), float(u['y']))) for u in own)
        if near < ring:
            errors.append(f'leg {leg} {s["comment"]} (seq {q}): its stand is {near:.1f} yd from its pack (want {ring} or more)')
    return errors


def _maraudon_south_vines_errors(steps, units):
    """Live run 13: the south vines' pull is a stand pull; its stand (the move row right before it, with the rest before that on
    the same spot) stands SOUTH_VINES_RING or more from every vine of the pull and within SOUTH_VINES_SHOT of each, and
    SOUTH_VINES_SW_CLEAR or more from the south-west vines (pulled later)."""
    errors = []
    leg2 = {k[1]: s for k, s in steps.items() if k[0] == 2}
    q = [seq for seq, s in leg2.items() if str(s['comment']) == 'pull south vines']
    w = [seq for seq, s in leg2.items() if str(s['comment']) == 'pull south-west vines']
    if len(q) != 1 or len(w) != 1:
        return ['no single south vines / south-west vines pull in leg 2']
    q, w = q[0], w[0]
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    if not int(leg2[q]['flags']) & STAND_PULL_FLAG:
        errors.append('pull south vines is no stand pull (live run 13: the tank walked round the vines into the south-west vines)')
    st, rest = leg2.get(q - 1), leg2.get(q - 2)
    if not st or st['kind'] != 'move' or str(st['comment']) != 'pull stand':
        return errors + ['pull south vines has no pull stand right before it']
    if not rest or rest['kind'] != 'rest' or math.dist(pos(rest), pos(st)) > 1.0:
        errors.append('pull south vines has no rest on its stand right before the stand')
    own = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (2, q)]
    sw = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (2, w)]
    d = [math.dist(pos(st), o) for o in own]
    if min(d) < SOUTH_VINES_RING:
        errors.append(f'the south vines\' stand is {min(d):.1f} yd from a vine (want {SOUTH_VINES_RING} or more)')
    if max(d) > SOUTH_VINES_SHOT:
        errors.append(f'the south vines\' stand is {max(d):.1f} yd from a vine (want {SOUTH_VINES_SHOT} or less: a shot)')
    dsw = min(math.dist(pos(st), o) for o in sw)
    if dsw < SOUTH_VINES_SW_CLEAR:
        errors.append(f'the south vines\' stand is {dsw:.1f} yd from the south-west vines (want {SOUTH_VINES_SW_CLEAR} or more)')
    return errors


def _maraudon_slimes_ramp_errors(steps, units):
    """Live run 14: the slimes ramp is a stand pull; the stand (the move row right before it, the rest before that on the same
    spot) is within SLIMES_RAMP_SHOT of the nearest slime and SLIMES_RAMP_MIN or more from every slime, and
    SLIMES_RAMP_SHAMBLER_CLEAR from the Cavern Shambler below the ramp."""
    errors = []
    leg2 = {k[1]: s for k, s in steps.items() if k[0] == 2}
    q = [seq for seq, s in leg2.items() if str(s['comment']) == 'pull slimes ramp']
    if len(q) != 1:
        return ['no single slimes ramp pull in leg 2']
    q = q[0]
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    if not int(leg2[q]['flags']) & STAND_PULL_FLAG:
        errors.append('pull slimes ramp is no stand pull (live run 14: the walk in fought on the ramp, a member fell to the shambler)')
    st, rest = leg2.get(q - 1), leg2.get(q - 2)
    if not st or st['kind'] != 'move' or str(st['comment']) != 'pull stand':
        return errors + ['pull slimes ramp has no pull stand right before it']
    if not rest or rest['kind'] != 'rest' or math.dist(pos(rest), pos(st)) > 1.0:
        errors.append('pull slimes ramp has no rest on its stand right before the stand')
    own = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (2, q)]
    d = [math.dist(pos(st), o) for o in own]
    if min(d) > SLIMES_RAMP_SHOT or min(d) < SLIMES_RAMP_MIN:
        errors.append(f'the slimes ramp stand is {min(d):.1f} yd from the nearest slime (want {SLIMES_RAMP_MIN}-{SLIMES_RAMP_SHOT})')
    if math.dist(pos(st), SLIMES_RAMP_SHAMBLER) < SLIMES_RAMP_SHAMBLER_CLEAR:
        errors.append('the slimes ramp stand is too close to the Cavern Shambler below the ramp')
    _, paths = P.read_spawns(349)
    lap = paths.get(SLIMES_RAMP_LOWER_LAP, [])
    if lap and min(math.dist(pos(st), n) for n in lap) < SLIMES_RAMP_LOWER_CLEAR:
        errors.append(f'the slimes ramp stand is {min(math.dist(pos(st), n) for n in lap):.1f} yd from the lower slime pair\'s lap '
                      f'(want {SLIMES_RAMP_LOWER_CLEAR:.0f} or more)')
    return errors


def _maraudon_leg2_start_errors(steps, units):
    """Every live pack within LEG2_START_CLEAR_YD of leg 2's first point (same storey) is a pack row of a leg 0/1 pull: a run from
    step 0 has killed it before leg 2 (live run 14's start at leg 2 met groups 8 and 9 of leg 1 alive there)."""
    errors = []
    spawns, _ = P.read_spawns(349)
    p0 = steps[(2, 0)]
    here = (float(p0['x']), float(p0['y']), float(p0['z']))
    earlier = {(int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1)) for u in units
               if int(u['leg']) < 2 and u['role'] != 'patrol'}
    for sp in spawns:
        if sp['entry'] in MARAUDON_NOT_HOSTILE or sp['path'] or abs(sp['z'] - here[2]) > 12.0:
            continue
        if math.dist(here, (sp['x'], sp['y'], sp['z'])) <= LEG2_START_CLEAR_YD and \
                (sp['entry'], round(sp['x'], 1), round(sp['y'], 1)) not in earlier:
            errors.append(f'the {sp["entry"]} spawn {sp["guid"]} by leg 2\'s first point is in no leg 0/1 pull row')
    return errors


def _maraudon_north_sisters_north_errors(steps):
    """Live runs 11 and 15 met the north sisters on their lap's north half only: their pull is a stand pull from the 12224 north
    stand, right after that pull (a rest and the stand between), and the stand is SISTER_LAP_REACH_YD or less from a lap node north
    of y -100 (the half where the runs met them)."""
    leg2 = {k[1]: s for k, s in steps.items() if k[0] == 2}
    q = [seq for seq, s in leg2.items() if str(s['comment']) == 'pull sisters north']
    n = [seq for seq, s in leg2.items() if str(s['comment']) == 'pull 12224 north']
    if len(q) != 1 or len(n) != 1:
        return ['no single pull sisters north / pull 12224 north in leg 2']
    q, n = q[0], n[0]
    errors = []
    if q != n + 3 or leg2[n + 1]['kind'] != 'rest' or str(leg2[n + 2]['comment']) != 'pull stand':
        errors.append('pull sisters north is not right after pull 12224 north (a rest and the stand between)')
    _, paths = P.read_spawns(349)
    north = [p for p in paths.get(800545660, []) if p[1] > -100.0]
    st = leg2.get(q - 1)
    if st and north and min(math.dist((float(st['x']), float(st['y']), float(st['z'])), p) for p in north) > SISTER_LAP_REACH_YD:
        errors.append('the north sisters\' stand is not by their lap\'s north half')
    return errors


# Live run 15's back-off at its step 290: the approach walk before group 14 (leg 2, from 769.3 -192.0 to 658.7 -105.1) passed packs
# no row named. Every hostile spawn within APPROACH_WAKE_YD of that walk (same storey) is a unit of a pull row before the walk's
# first point that comes that close (pull stands aside), but for the patrol of group 14 (pulled after the walk).
APPROACH_FROM = (769.333, -192.0)
APPROACH_TO = (658.667, -105.067)
APPROACH_WAKE_YD = 22.0
APPROACH_LATER = set()
# Spawns that wander (creature.wander_distance, MovementType 1): the wake check takes their radius off the distance.
APPROACH_WANDER = {20054587: 1.0, 20054590: 1.0, 20054628: 1.0, 20054641: 3.0, 20054654: 1.0, 20054655: 3.0, 20054656: 1.0,
                   20054657: 1.0}
# Patrol lanes (the lap's segments) of a patrol still alive at a row: a stand or rest keeps LANE_STAND_YD from them (the stand of
# the patrol's own pull aside), a walk LANE_WALK_YD.
LANE_STAND_YD = 25.0
LANE_WALK_YD = 15.0


def _maraudon_approach_errors(steps, units):
    errors = []
    spawns, paths = P.read_spawns(349)
    by_guid = {sp['guid']: sp for sp in spawns}
    order = sorted(k for k in steps if k[0] == 2)
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    i0 = [i for i, k in enumerate(order) if steps[k]['kind'] == 'move' and math.dist(pos(steps[k])[:2], APPROACH_FROM) < 0.01]
    i1 = [i for i, k in enumerate(order) if steps[k]['kind'] == 'move' and math.dist(pos(steps[k])[:2], APPROACH_TO) < 0.01]
    if not i0 or not i1:
        return ['the approach walk before group 14 is gone']
    walk = [(i, pos(steps[order[i]])) for i in range(i0[0], i1[0] + 1)
            if steps[order[i]]['kind'] in ('move', 'rest') and str(steps[order[i]]['comment']) != 'pull stand']
    pulled_at = {}
    for i, k in enumerate(order):
        if steps[k]['kind'] == 'pull':
            for u in units:
                if (int(u['leg']), int(u['seq'])) == k and u['role'] != 'patrol':
                    pulled_at.setdefault((int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1)), i)
    def seg(p, a, b):
        dx, dy = b[0] - a[0], b[1] - a[1]
        L = dx * dx + dy * dy
        t_ = 0.0 if not L else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / L))
        return math.hypot(p[0] - a[0] - t_ * dx, p[1] - a[1] - t_ * dy)
    for sp in spawns:
        if sp['entry'] in MARAUDON_NOT_HOSTILE or sp['guid'] in APPROACH_LATER:
            continue
        p = (sp['x'], sp['y'], sp['z'])
        reach = APPROACH_WAKE_YD + APPROACH_WANDER.get(sp['guid'], 0.0)
        first = None
        for (ia, a), (ib, b) in zip(walk, walk[1:]):
            if abs(p[2] - b[2]) <= 8.0 and seg(p, a, b) < reach:
                first = ib
                break
        if first is None:
            continue
        at = pulled_at.get((sp['entry'], round(sp['x'], 1), round(sp['y'], 1)))
        if at is None or at > first:
            errors.append(f'the {sp["entry"]} spawn {sp["guid"]} beside the approach walk (row {first}) is pulled '
                          f'{"nowhere" if at is None else "only at row " + str(at)} before the walk passes it')
    # Patrol lanes: a patrol (its own path, or a formation member of one) is dead from the wait_clear right after its own pull.
    dead_at = {}
    for i, k in enumerate(order):
        if steps[k]['kind'] == 'pull' and i + 1 < len(order) and steps[order[i + 1]]['kind'] == 'wait_clear':
            for u in units:
                if (int(u['leg']), int(u['seq'])) == k and u['role'] != 'patrol':
                    dead_at.setdefault((int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1)), i + 1)
    lanes = []
    for sp in spawns:
        leader = by_guid.get(MARAUDON_FORMATIONS.get(sp['guid'], 0))
        pid = sp['path'] or (leader['path'] if leader else 0)
        nodes = paths.get(pid, [])
        if not nodes or sp['entry'] in MARAUDON_NOT_HOSTILE or sp['guid'] in MARAUDON_LAP_LEFT:
            continue
        lap = [(sp['x'], sp['y'], sp['z'])] + nodes + [nodes[0]]
        if min(seg(q, a, b) for (_, q) in walk for a, b in zip(lap, lap[1:])) > 40.0:
            continue
        key = (int(sp['entry']), round(sp['x'], 1), round(sp['y'], 1))
        dead = dead_at.get(key, math.inf)
        if max(math.dist(a[:2], b[:2]) for a in lap for b in lap) < 5.0 and key in pulled_at:
            dead = min(dead, pulled_at[key] + 1)  # a path that stays on its spot (20054636: two nodes at one point) is no patrol
        lanes.append((sp, lap, dead))
    def lane_d(q, lap):
        return min(seg(q, a, b) for a, b in zip(lap, lap[1:]) if abs(q[2] - b[2]) <= 8.0) if \
            any(abs(q[2] - b[2]) <= 8.0 for b in lap) else math.inf
    for i in range(i0[0], i1[0] + 1):
        r = steps[order[i]]
        stand = r['kind'] == 'rest' or str(r['comment']) == 'pull stand'
        if not stand:
            continue
        nxt = next((j for j in range(i + 1, len(order)) if steps[order[j]]['kind'] in ('pull', 'boss')), None)
        own = {(int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1)) for u in units
               if nxt is not None and (int(u['leg']), int(u['seq'])) == order[nxt]}
        for sp, lap, dead in lanes:
            if i >= dead or (int(sp['entry']), round(sp['x'], 1), round(sp['y'], 1)) in own:
                continue
            d = lane_d(pos(r), lap)
            if d < LANE_STAND_YD:
                errors.append(f'leg 2 seq {order[i][1]} ({r["comment"][:24]}) is {d:.1f} yd from the lane of the living '
                              f'{sp["entry"]} patrol {sp["guid"]} (want {LANE_STAND_YD:.0f} or more)')
    for (ia, a), (ib, b) in zip(walk, walk[1:]):
        n = max(1, math.ceil(math.dist(a, b)))
        for sp, lap, dead in lanes:
            if ib >= dead:
                continue
            d = min(lane_d(tuple(a[c] + (b[c] - a[c]) * s / n for c in range(3)), lap) for s in range(n + 1))
            if d < LANE_WALK_YD:
                errors.append(f'the approach walk row {ia} -> {ib} passes {d:.1f} yd from the lane of the living {sp["entry"]} '
                              f'patrol {sp["guid"]} (want {LANE_WALK_YD:.0f} or more)')
    return errors


# Live run 15 started at leg 1 (step 60) and met leg 0's last packs (its seq 52-56: larvae, lashers and vines) on leg 1's opening
# walk. Every live pack within LEG1_START_CLEAR_YD of leg 1's first six points is a pack row of a leg 0 pull: a run from step 0
# has killed it by then.
LEG1_START_CLEAR_YD = 25.0


def _maraudon_leg1_start_errors(steps, units):
    errors = []
    spawns, _ = P.read_spawns(349)
    pts = [(float(steps[(1, i)]['x']), float(steps[(1, i)]['y']), float(steps[(1, i)]['z'])) for i in range(6)]
    leg0 = {(int(u['entry']), round(float(u['x']), 1), round(float(u['y']), 1)) for u in units
            if int(u['leg']) == 0 and u['role'] != 'patrol'}
    for sp in spawns:
        if sp['entry'] in MARAUDON_NOT_HOSTILE or sp['path']:
            continue
        p = (sp['x'], sp['y'], sp['z'])
        if any(abs(p[2] - q[2]) <= 8.0 and math.dist(p[:2], q[:2]) <= LEG1_START_CLEAR_YD for q in pts) and \
                (sp['entry'], round(sp['x'], 1), round(sp['y'], 1)) not in leg0:
            errors.append(f'the {sp["entry"]} spawn {sp["guid"]} by leg 1\'s opening walk is in no leg 0 pull row')
    return errors


def test_maraudon_orange_vines_fix():
    """Issue #946: Maraudon (orange) legs 1 and 2 and the rooted Constrictor Vines 12220.

    The plan is replayed from its migrations in name order (the plan file, the #929 leg 0 fix, the #946 legs 1-2 fix). Leg 1
    clears the room of groups 0-3 from its edge one pack at a time (group 3, the sisters and the lasher, group 0; no move of the
    old path through the room), then groups 6, 8, 9, 7 and the boss; groups 4 and 5 (on the ledge and the west corridor that leg 1
    never walks: 265 yd round on the navmesh) are leg 2's pulls, each with a stand; leg 2 also pulls the four packs its moves pass
    (MARAUDON_LEG2_NEW_PACKS). _maraudon_vines_errors checks every move and stand of both legs against the living vines,
    lashers and sisters. The migration touches only legs 1 and 2, is idempotent, its count header is the replayed plan, its unit rows
    are map 349 spawns and no spawn is a unit row of two steps."""
    errors = []
    world = os.path.join(ROOT, 'sql', 'world')
    files = [os.path.join(world, f) for f in (MARAUDON_PLAN, MARAUDON_SLUDGE_FIX, MARAUDON_VINES_FIX)]
    have = [f for f in files if os.path.exists(f)]
    if len(have) != 3:
        errors.append(f'{MARAUDON_VINES_FIX} is gone')
    steps3, units3, legs3 = _replay_maraudon_orange(have)
    larva = os.path.join(world, MARAUDON_LARVA_FIX)
    if not os.path.exists(larva):
        errors.append(f'{MARAUDON_LARVA_FIX} is gone')
    leg0fix = os.path.join(world, MARAUDON_LEG0_FIX)
    if not os.path.exists(leg0fix):
        errors.append(f'{MARAUDON_LEG0_FIX} is gone')
    first = os.path.join(world, MARAUDON_LARVA_FIRST)
    if not os.path.exists(first):
        errors.append(f'{MARAUDON_LARVA_FIRST} is gone')
    live11 = os.path.join(world, MARAUDON_LEG2_LIVE11)
    if not os.path.exists(live11):
        errors.append(f'{MARAUDON_LEG2_LIVE11} is gone')
    live13 = os.path.join(world, MARAUDON_LEG2_LIVE13)
    if not os.path.exists(live13):
        errors.append(f'{MARAUDON_LEG2_LIVE13} is gone')
    live14 = os.path.join(world, MARAUDON_LEG2_LIVE14)
    if not os.path.exists(live14):
        errors.append(f'{MARAUDON_LEG2_LIVE14} is gone')
    live15 = os.path.join(world, MARAUDON_LEG2_LIVE15)
    if not os.path.exists(live15):
        errors.append(f'{MARAUDON_LEG2_LIVE15} is gone')
    rev18 = os.path.join(world, MARAUDON_LEG2_REVIEW18)
    if not os.path.exists(rev18):
        errors.append(f'{MARAUDON_LEG2_REVIEW18} is gone')
    live17 = os.path.join(world, MARAUDON_LEG2_LIVE17)
    if not os.path.exists(live17):
        errors.append(f'{MARAUDON_LEG2_LIVE17} is gone')
    extra = [f for f in (larva, leg0fix, first, live11, live13, live14, live15, rev18, live17) if os.path.exists(f)]
    steps4, units4, legs4 = _replay_maraudon_orange(have + extra[:1] if os.path.exists(larva) else have)
    steps, units, legs = _replay_maraudon_orange(have + extra)
    errors.extend(_maraudon_leg0_live9_errors(steps, units))
    errors.extend(_maraudon_larva_first_errors(steps, units))
    errors.extend(_maraudon_larva_gate_errors(steps, units))
    errors.extend(_maraudon_own_stand_errors(steps, units))
    errors.extend(_maraudon_south_vines_errors(steps, units))
    errors.extend(_maraudon_slimes_ramp_errors(steps, units))
    errors.extend(_maraudon_leg2_start_errors(steps, units))
    errors.extend(_maraudon_approach_errors(steps, units))
    errors.extend(_maraudon_leg1_start_errors(steps, units))
    errors.extend(_maraudon_north_sisters_north_errors(steps))
    errors.extend(_maraudon_larva_gate_errors(steps, units, leg=2, comment='pull sisters north', own=(20054566, 20054567),
                                              path=800545660, who='north sisters'))
    errors.extend(_maraudon_fight_forward_errors(steps))
    errors.extend(_maraudon_vines_errors(steps, units))
    errors.extend(_maraudon_sisters_errors(steps, units))
    errors.extend(_maraudon_north_sisters_errors(steps, units))
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    leg1 = {k[1]: s for k, s in steps.items() if k[0] == 1}
    leg2 = {k[1]: s for k, s in steps.items() if k[0] == 2}
    for seq, s in sorted(leg1.items()):
        if s['kind'] == 'move' and any(math.dist(pos(s)[:2], p) < 3.0 for p in MARAUDON_ROOM_PATH):
            errors.append(f'leg 1 seq {seq} is a move of the old path through the room ({s["x"]} {s["y"]})')
    by_step = {}
    for u in units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    for name, packs in MARAUDON_LEDGE_PACKS.items():
        for leg, rows in ((1, leg1), (2, leg2)):
            for seq, s in rows.items():
                us = [pos(u) for u in by_step.get((leg, seq), [])]
                if s['kind'] == 'pull' and any(math.dist(u, p) < 0.01 for u in us for p in packs) and (leg != 2 or str(s['comment']) != name):
                    errors.append(f'the ledge pack {name} is pulled at leg {leg} seq {seq} ({s["comment"]}), not by leg 2\'s {name!r}')
        if not [s for s in leg2.values() if str(s['comment']) == name]:
            errors.append(f'leg 2 has no {name!r} row')
    for name, packs in MARAUDON_LEG2_NEW_PACKS.items():
        found = [seq for seq, s in leg2.items() if str(s['comment']) == name and s['kind'] == 'pull']
        if len(found) != 1:
            errors.append(f'leg 2 has {len(found)} {name!r} rows, not one')
            continue
        rows = by_step.get((2, found[0]), [])
        got = sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3))
                     for u in rows if u['role'] != 'patrol')
        if got != sorted(packs):
            errors.append(f'leg 2 {name!r}: units {got}')
        pat = sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3))
                     for u in rows if u['role'] == 'patrol')
        if pat != sorted(MARAUDON_LEG2_PATROLS.get(name, [])):
            errors.append(f'leg 2 {name!r}: patrol units {pat}')
    # Every unit row is a spawn of map 349 and no spawn is named by two steps of the plan (one row binds one spawn).
    spawns, _ = P.read_spawns(349)
    keys = {(int(sp['entry']), round(sp['x'], 3), round(sp['y'], 3), round(sp['z'], 3)) for sp in spawns}
    seen = {}
    for u in units:
        key = (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3))
        if int(u['leg']) in (1, 2) and key not in keys:
            errors.append(f'leg {u["leg"]} seq {u["seq"]} unit {u["entry"]} at {key[1:]} is not a spawn of map 349')
        seen.setdefault(key, set()).add((int(u['leg']), int(u['seq'])))
    for key, where in seen.items():
        if len(where) > 1 and any(l in (1, 2) for l, _ in where):
            errors.append(f'the spawn {key} is a unit row of {sorted(where)}')
    # Every leg's seqs are 0.. and every unit row sits on a step.
    for leg in {k[0] for k in steps}:
        seqs = sorted(k[1] for k in steps if k[0] == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} seqs are not 0..{len(seqs) - 1}')
    for k in by_step:
        if k not in steps:
            errors.append(f'unit rows on leg {k[0]} seq {k[1]} with no step')
    if len(have) != 3:
        return errors
    path = files[2]
    text = open(path, encoding='utf-8').read()
    code = re.sub(r'^--.*$', '', text, flags=re.M)
    if re.search(r"(UPDATE|INSERT INTO|DELETE FROM) `ai_dungeon_(plan|leg|boss|leg_need)`", code):
        errors.append('the migration touches the plan, leg, leg_need or boss rows (rows of legs 1 and 2 only)')
    if set(re.findall(r"^\('(\w+)', (\d+), \d+,", code, re.M)) != {('maraudon_orange', '1'), ('maraudon_orange', '2')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_orange legs 1 and 2')
    if set(re.findall(r"`plan` = '(\w+)' AND `leg` IN \(([\d, ]+)\)", code)) != {('maraudon_orange', '1, 2')}:
        errors.append('the migration deletes other rows than maraudon_orange legs 1 and 2')
    head = header_counts(path, 'maraudon_orange')
    want = (legs3, len(steps3), sum(1 for s in steps3.values() if s['kind'] == 'pull'), len(units3))
    if head != want:
        errors.append(f'the count header says {head}, the replayed plan is {want}')
    # Idempotent: the migration again over the replayed rows changes nothing.
    again, again_units, _ = _replay_maraudon_orange(files + [path])
    if again != steps3 or sorted(map(str, again_units)) != sorted(map(str, units3)):
        errors.append('the migration is not idempotent')
    # Legs 0 and 3-6 are the earlier files' rows.
    before, before_units, _ = _replay_maraudon_orange(files[:2])
    if {k: s for k, s in before.items() if k[0] not in (1, 2)} != {k: s for k, s in steps3.items() if k[0] not in (1, 2)} or \
            sorted(str(u) for u in before_units if int(u['leg']) not in (1, 2)) != \
            sorted(str(u) for u in units3 if int(u['leg']) not in (1, 2)):
        errors.append('the migration changed a row of another leg')
    # Every old pull and boss row of legs 1 and 2 is still there (same point, radius, entries and units), in leg 1 or leg 2.
    # A patrol unit row that moved to the patrol's own pull (MARAUDON_MOVED_PATROL_ROWS) is no part of the old row's key.
    def pull_key(s, us):
        return (s['kind'], round(float(s['x']), 3), round(float(s['y']), 3), float(s['radius']), str(s['entries']),
                tuple(sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in us
                             if not (u['role'] == 'patrol' and
                                     (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) in MARAUDON_MOVED_PATROL_ROWS))))
    before_by = {}
    for u in before_units:
        before_by.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    old_pulls = sorted(pull_key(s, before_by.get(k, [])) for k, s in before.items() if k[0] in (1, 2) and s['kind'] in ('pull', 'boss'))
    new_pulls = [pull_key(s, by_step.get(k, [])) for k, s in steps.items() if k[0] in (1, 2) and s['kind'] in ('pull', 'boss')]
    missing = [p for p in old_pulls if p not in new_pulls]
    if missing:
        errors.append(f'{len(missing)} old pull/boss rows of legs 1-2 are gone: {missing[:2]}')
    if len(new_pulls) != len(old_pulls) + len(MARAUDON_LEG2_NEW_PACKS):
        errors.append(f'{len(new_pulls)} pull/boss rows in legs 1-2, want {len(old_pulls)} + {len(MARAUDON_LEG2_NEW_PACKS)}')
    if leg1 and leg1[max(leg1)]['kind'] != 'boss':
        errors.append('leg 1 does not end on its boss')
    # The larva migration (2026_12_06_04): leg 0 rows only, idempotent, its count header the whole replayed plan, legs 1-6 as before.
    if os.path.exists(larva):
        text4 = open(larva, encoding='utf-8').read()
        code4 = re.sub(r'^--.*$', '', text4, flags=re.M)
        if set(re.findall(r"^\('(\w+)', (\d+), \d+,", code4, re.M)) != {('maraudon_orange', '0')} or \
                re.search(r"(UPDATE|INSERT INTO|DELETE FROM) `ai_dungeon_(plan|leg|boss|leg_need)`", code4):
            errors.append('the larva migration writes other rows than maraudon_orange leg 0')
        head4 = header_counts(larva, 'maraudon_orange')
        want4 = (legs4, len(steps4), sum(1 for s in steps4.values() if s['kind'] == 'pull'), len(units4))
        if head4 != want4:
            errors.append(f'the larva migration\'s count header says {head4}, the replayed plan is {want4}')
        again4, again4_units, _ = _replay_maraudon_orange(files + [larva, larva])
        if again4 != steps4 or sorted(map(str, again4_units)) != sorted(map(str, units4)):
            errors.append('the larva migration is not idempotent')
        if {k: s for k, s in steps3.items() if k[0] != 0} != {k: s for k, s in steps4.items() if k[0] != 0}:
            errors.append('the larva migration changed a row of another leg')
    # The leg 0 live-run-9 migration (2026_12_06_05) and the larva-first one (2026_12_07_01): leg 0 rows only, idempotent, each count
    # header the plan replayed through it, the other legs as before.
    chain = [larva, leg0fix, first, live11, live13, live14, live15, rev18, live17]
    if all(os.path.exists(f) for f in chain):
        prev_steps = steps4
        for i, mig in enumerate(chain[1:], start=1):
            upto = files + chain[:i + 1]
            st_i, un_i, lg_i = _replay_maraudon_orange(upto)
            code_i = re.sub(r'^--.*$', '', open(mig, encoding='utf-8').read(), flags=re.M)
            name_i = os.path.basename(mig)
            leg_i = '2' if mig in (live11, live13, live14, live15, rev18, live17) else '0'
            if set(re.findall(r"^\('(\w+)', (\d+), \d+,", code_i, re.M)) != {('maraudon_orange', leg_i)} or \
                    re.search(r"(UPDATE|INSERT INTO|DELETE FROM) `ai_dungeon_(plan|leg|boss|leg_need)`", code_i):
                errors.append(f'{name_i} writes other rows than maraudon_orange leg {leg_i}')
            head_i = header_counts(mig, 'maraudon_orange')
            want_i = (lg_i, len(st_i), sum(1 for x in st_i.values() if x['kind'] == 'pull'), len(un_i))
            if head_i != want_i:
                errors.append(f'{name_i}: the count header says {head_i}, the replayed plan is {want_i}')
            again_i, again_u, _ = _replay_maraudon_orange(upto + [mig])
            if again_i != st_i or sorted(map(str, again_u)) != sorted(map(str, un_i)):
                errors.append(f'{name_i} is not idempotent')
            if {k: x for k, x in prev_steps.items() if k[0] != int(leg_i)} != {k: x for k, x in st_i.items() if k[0] != int(leg_i)}:
                errors.append(f'{name_i} changed a row of another leg')
            prev_steps = st_i
    return errors


MARAUDON_LAKE_HYDRAS_FIX = '2026_12_10_44_tortoisebots_plan_maraudon_orange_lake_hydras.sql'


def test_maraudon_orange_lake_hydras():
    """Issue #946, live run maro-full5-0659: the two Thessala Hydras 12207 on the lake floor are left alone.

    Leg 4 seq 112 walked 163 yd across the lake to the floor under pull group 7 and the run paused there ("cmd move ... refused:
    unreachable ... crosses or ends in liquid"; the lake surface is z -196.5 and both hydras sit 10-12 yd below it, out of reach
    from the surface). They are optional trash, no gate needs them, and seq 115 returns to the same shore point. The migration
    makes seq 112 a move to seq 111's shore point and seq 113/114 plain moves on it (their 12207 unit rows deleted); no step is
    added or dropped. This test replays the plan without the later leg 5 migration (`2026_12_10_47`, which deletes the leg 5
    seq 141/142 rows and lowers the plan's count header) and without the later rest-row migration (`2026_12_11_51`, which moves
    the rests of legs 0-2): its count header is that replayed plan, it changes no other row or leg, and it is idempotent."""
    path = os.path.join(ROOT, 'sql', 'world', MARAUDON_LAKE_HYDRAS_FIX)
    if not os.path.exists(path):
        return [f'{MARAUDON_LAKE_HYDRAS_FIX} is missing']
    problems = []
    rows, units = final_plan('maraudon_orange', skip=('rest_rows', 'rotgrip_dry'))
    old_rows, old_units = final_plan('maraudon_orange', skip=('lake_hydras', 'rest_rows', 'rotgrip_dry'))
    shore = (-23.2, -430.933, -194.795)
    lake_comment = ('lake hydras left alone: the party stays on the shore (maro-full5-0659)',
                    'Thessala Hydra left alone (lake floor, out of reach from the surface; maro-full5-0659)',
                    'Thessala Hydra left alone (lake floor, out of reach from the surface; maro-full5-0659)')
    for seq, comment in zip((112, 113, 114), lake_comment):
        s = rows.get((4, seq))
        if s is None:
            problems.append(f'leg 4 seq {seq} is missing')
            continue
        if (s['kind'] != 'move' or int(s['entry']) != 0 or str(s['entries']) != '' or float(s['radius']) != 0.0 or
                int(s['param']) != 0 or int(s['flags']) != 0):
            problems.append(f'leg 4 seq {seq} is {s["kind"]} entry {s["entry"]} entries {s["entries"]!r} radius {s["radius"]} '
                            f'param {s["param"]} flags {s["flags"]}, not a plain move')
        if (round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3)) != shore:
            problems.append(f'leg 4 seq {seq} stands at {(s["x"], s["y"], s["z"])}, not on the shore point {shore}')
        if str(s['comment']) != comment:
            problems.append(f'leg 4 seq {seq} comment {s["comment"]!r}, want {comment!r}')
    if any(int(u['leg']) == 4 and int(u['seq']) in (113, 114) for u in units):
        problems.append('a unit row is still on leg 4 seq 113 or 114')
    if any(leg == 4 and 112 <= seq <= 114 and (str(s['entries']) == '12207' or int(s['entry']) == 12207)
           for (leg, seq), s in rows.items()):
        problems.append('leg 4 seq 112-114 still names 12207')
    leg4_seqs = sorted(seq for leg, seq in rows if leg == 4)
    if leg4_seqs != list(range(len(leg4_seqs))):
        problems.append(f'leg 4 seqs are not 0..{len(leg4_seqs) - 1}')
    wet = [(seq, s['z']) for (leg, seq), s in rows.items() if leg == 4 and 111 <= seq <= 115 and float(s['z']) < -196.0]
    if wet:
        problems.append(f'leg 4 seq 111-115 stands below the lake surface z -196.5: {wet}')

    def row_key(s):
        return (int(s['leg']), int(s['seq']), s['kind'], int(s['entry']), round(float(s['x']), 3),
                round(float(s['y']), 3), round(float(s['z']), 3), round(float(s['radius']), 3), int(s['item']),
                int(s['param']), int(s['flags']), int(s['timeout_s']), str(s['entries']), str(s['comment']), int(s['door']))

    def unit_key(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), str(u['role']), str(u['comment']))

    want_rows = {k: row_key(s) for k, s in old_rows.items()}
    for seq in (112, 113, 114):
        want_rows[(4, seq)] = row_key(rows[(4, seq)])
    if {k: row_key(s) for k, s in rows.items()} != want_rows:
        changed = sorted(k for k, s in rows.items()
                         if old_rows.get(k) is not None and row_key(s) != row_key(old_rows[k]))
        gone = sorted(k for k in old_rows if k not in rows)
        new = sorted(k for k in rows if k not in old_rows)
        problems.append(f'the migration changed more than leg 4 seq 112-114: changed {changed[:4]}, gone {gone[:4]}, new {new[:4]}')
    if sorted(map(str, (unit_key(u) for u in units))) != \
            sorted(str(unit_key(u)) for u in old_units if not (int(u['leg']) == 4 and int(u['seq']) in (113, 114))):
        problems.append('the unit rows other than leg 4 seq 113/114 differ from the plan without the migration')
    for key in ((4, 120), (5, 141), (5, 142)):
        if key not in rows or key not in old_rows or row_key(rows[key]) != row_key(old_rows[key]):
            problems.append(f'leg {key[0]} seq {key[1]} is not the row of the plan without the migration')
    g120 = rows.get((4, 120))
    if g120 is None or g120['kind'] != 'pull' or str(g120['entries']) != '12207' or round(float(g120['z']), 3) != -189.89:
        problems.append(f'leg 4 seq 120 is not the dry 12207 pull group 9 row ({g120})')
    pulls = sum(1 for s in rows.values() if s['kind'] == 'pull')
    legs = len({leg for leg, _ in rows})
    counts = (legs, len(rows), pulls, len(units))
    head = header_counts(path, 'maraudon_orange')
    if counts != (7, 944, 141, 400):
        problems.append(f'the replayed plan is {counts}, want (7, 944, 141, 400)')
    if head != counts:
        problems.append(f'the count header says {head}, the replayed plan is {counts}')
    text = open(path, encoding='utf-8').read()
    again_rows, again_units = apply_migration(dict(rows), [dict(u) for u in units], text, 'maraudon_orange')
    if {k: row_key(s) for k, s in again_rows.items()} != {k: row_key(s) for k, s in rows.items()} or \
            sorted(map(str, (unit_key(u) for u in again_units))) != sorted(map(str, (unit_key(u) for u in units))):
        problems.append('the migration is not idempotent')
    return problems


MARAUDON_ROTGRIP_DRY_FIX = '2026_12_10_47_tortoisebots_plan_maraudon_orange_rotgrip_dry.sql'


def test_maraudon_orange_rotgrip_dry():
    """Issue #946, live run maro-full6-1541: leg 5 ends on the dry upper floor and the party goes on to Princess Theradras.

    Leg 5 seq 140 (move -25.930 -117.220 -205.430) stands on the lake floor, 313 yd from the south shore, and the move there is
    refused ("unreachable ... crosses or ends in liquid"; the lake surface is z -196.5); seq 141/142 pull the two Thessala
    Hydras 12207 on the floor and seq 143 is Rotgrip 13596, whose spawn and waypoint path lie 3-10 yd under the surface (he is
    never on land). No gate needs them, and leg 5 seq 63-68 already climb to the upper floor (seq 68 is 60 yd from leg 6 seq 0
    on the same level), so the migration deletes leg 5 seq 69 and later: 75 step rows and 3 unit rows, no seq renumbered,
    leg 6 untouched. The later rest-row migration (`2026_12_11_51`, legs 0-2) is skipped by both replays: this fix touches
    neither. Its count header is the replayed plan and a second run writes the same rows."""
    path = os.path.join(ROOT, 'sql', 'world', MARAUDON_ROTGRIP_DRY_FIX)
    if not os.path.exists(path):
        return [f'{MARAUDON_ROTGRIP_DRY_FIX} is missing']
    problems = []
    rows, units = final_plan('maraudon_orange', skip='rest_rows')
    old_rows, old_units = final_plan('maraudon_orange', skip=('rest_rows', 'rotgrip_dry'))

    def row_key(s):
        return (int(s['leg']), int(s['seq']), s['kind'], int(s['entry']), round(float(s['x']), 3),
                round(float(s['y']), 3), round(float(s['z']), 3), round(float(s['radius']), 3), int(s['item']),
                int(s['param']), int(s['flags']), int(s['timeout_s']), str(s['entries']), str(s['comment']), int(s['door']))

    def unit_key(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), str(u['role']), str(u['comment']))

    leg5 = sorted(seq for leg, seq in rows if leg == 5)
    if leg5 != list(range(69)):
        problems.append(f'leg 5 seqs are not 0..68 ({len(leg5)} rows)')
    top = rows.get((5, 68))
    if top is None or (str(top['kind']), round(float(top['x']), 3), round(float(top['y']), 3),
                       round(float(top['z']), 3)) != ('move', 20.748, -19.953, -127.356):
        problems.append(f'leg 5 seq 68 is {top}, not the dry-floor move 20.748 -19.953 -127.356')
    if any(int(s['entry']) in (12207, 13596) or {x for x in str(s['entries']).split(',') if x} & {'12207', '13596'}
           for (leg, seq), s in rows.items() if leg == 5):
        problems.append('leg 5 still names 12207 or 13596')
    if any(int(u['leg']) == 5 and int(u['entry']) in (12207, 13596) for u in units):
        problems.append('a leg 5 unit row still names 12207 or 13596')
    wet = [(seq, s['z']) for (leg, seq), s in rows.items() if leg == 5 and float(s['z']) < -196.0]
    if wet:
        problems.append(f'leg 5 rows stand below the lake surface z -196.5: {wet}')

    got_rows = {k: row_key(s) for k, s in rows.items()}
    want_rows = {k: row_key(s) for k, s in old_rows.items() if k[0] != 5 or k[1] < 69}
    if got_rows != want_rows:
        changed = sorted(k for k in set(got_rows) & set(want_rows) if got_rows[k] != want_rows[k])
        gone = sorted(k for k in want_rows if k not in got_rows)
        new = sorted(k for k in got_rows if k not in want_rows)
        problems.append(f'the migration changed more than leg 5 seq 69 and later: changed {changed[:4]}, gone {gone[:4]}, '
                        f'new {new[:4]}')
    got_units = sorted(str(unit_key(u)) for u in units)
    want_units = sorted(str(unit_key(u)) for u in old_units if not (int(u['leg']) == 5 and int(u['seq']) >= 69))
    if got_units != want_units:
        problems.append('a unit row other than leg 5 seq 69 and later differs from the plan without the migration')
    dropped = (len(old_rows) - len(rows), len(old_units) - len(units))
    if dropped != (75, 3):
        problems.append(f'the migration drops {dropped[0]} step rows and {dropped[1]} unit rows, want 75 and 3')

    pulls = sum(1 for s in rows.values() if s['kind'] == 'pull')
    counts = (len({leg for leg, _ in rows}), len(rows), pulls, len(units))
    if counts != (7, 869, 139, 397):
        problems.append(f'the replayed plan is {counts}, want (7, 869, 139, 397)')
    head = header_counts(path, 'maraudon_orange')
    if head != counts:
        problems.append(f'the count header says {head}, the replayed plan is {counts}')

    text = open(path, encoding='utf-8').read()
    again_rows, again_units = apply_migration(dict(rows), [dict(u) for u in units], text, 'maraudon_orange')
    if {k: row_key(s) for k, s in again_rows.items()} != got_rows or \
            sorted(str(unit_key(u)) for u in again_units) != got_units:
        problems.append('the migration is not idempotent')
    return problems


MARAUDON_REST_ROWS_FIX = '2026_12_11_51_tortoisebots_plan_maraudon_orange_rest_rows.sql'
MARAUDON_REST_LEG0 = (896.9, -313.1, -48.1)      # leg 0's bypass path point: off the Spewed Larva's lap
MARAUDON_REST_LEG1 = (957.3, -98.9, -63.1)       # leg 1's path point: 26.1 yd from group 8
MARAUDON_GROUP12_UNIT = (12219, 926.689, -312.426, -49.711)
MARAUDON_GROUP12_STAND_FIX = '2026_12_11_78_tortoisebots_plan_maraudon_orange_group12_stand.sql'
MARAUDON_GROUP12_STAND = (907.48, -325.02, -48.77)   # leg 0's dry pull stand south of the pool
MARAUDON_LEG1_REST_FIX = '2026_12_12_92_tortoisebots_plan_maraudon_orange_leg1_rest_off_lasher.sql'
MARAUDON_LEG1_REST = (950.0, -185.0, -63.33)         # leg 1's group 3 stand: 40.4 yd from the wandering lasher 20054449
MARAUDON_LEG1_REST_YD = 22.0                         # no living pack or lane may stand closer than this to leg 1's full rest
MARAUDON_LEG1_UNIT_SPAWN_YD = 5.0                    # the plan check's unit-to-spawn match (kPlanUnitSpawnYd, TbPlanMatch.h)


def test_maraudon_orange_rest_rows():
    """Issue #946, live run maro-full7-2138: the rests off the larva lap and out of group 8's reach, an ordinary rest before
    three full rests.

    Step 34's full rest stood where the wait_clear left the party (917.64 -337.31), 7.1 yd from the Spewed Larva's lap
    800541270, and a fresh larva walked into it about once a minute (19 fights, 0 kills, the 60 s cap ran out twice); step 80's
    full rest stood 951.68 -84.91, 14-15 yd from group 8's lasher and vines, which woke them and then hit the cap at 32 % mana;
    step 98's full rest hit its cap straight after the junction vines because a rest row without flag 1048576 runs the ordinary
    gate and never pauses. The migration moves leg 0's rest to the bypass path point (38.7 yd from the lap), puts an ordinary
    rest row before the full one and moves group 12's pull onto the rest point; leg 1's two rests move to the path point 26.1 yd
    from group 8; leg 2 gets an ordinary rest before its full rest. No step is added or dropped, its count header is the replayed
    plan, its unit rows keep the old rows' points and a second run writes the same rows."""
    path = os.path.join(ROOT, 'sql', 'world', MARAUDON_REST_ROWS_FIX)
    if not os.path.exists(path):
        return [f'{MARAUDON_REST_ROWS_FIX} is missing']
    problems = []
    rows, units = final_plan('maraudon_orange', skip=('group12_stand', 'leg1_rest_off_lasher'))
    old_rows, old_units = final_plan('maraudon_orange', skip=('rest_rows', 'group12_stand', 'leg1_rest_off_lasher'))

    def row_key(s):
        return (int(s['leg']), int(s['seq']), s['kind'], int(s['entry']), round(float(s['x']), 3),
                round(float(s['y']), 3), round(float(s['z']), 3), round(float(s['radius']), 3), int(s['item']),
                int(s['param']), int(s['flags']), int(s['timeout_s']), str(s['entries']), str(s['comment']), int(s['door']))

    def unit_key(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), str(u['role']), str(u['comment']))

    def point(s):
        return (round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3))

    def yd2(a, b):
        return math.dist(a[:2], b[:2])

    # The migration's own rows, as written.
    want = {
        (0, 34): ('move', 0, 896.900, -313.100, -48.100, 0.0, 0, 0, 0, 0, '',
                  'off the larva lap before the rests: 38.7 yd from path 800541270, 29.8 yd from group 12 (seq 26 point; '
                  'maro-full7-2138 step 34: the rest on the wait spot, 7.1 yd from the lap, met a fresh larva every minute '
                  'and hit its cap twice)'),
        (0, 35): ('rest', 0, 896.900, -313.100, -48.100, 0.0, 0, 0, 0, 0, '',
                  'rest to the ordinary lines first; the full rest after it then has its own 60 s (maro-full7-2138 step 34)'),
        (0, 36): ('rest', 0, 896.900, -313.100, -48.100, 0.0, 0, 0, 1048576, 0, '',
                  'rest to the full lines before the pull, off the larva lap'),
        (0, 37): ('pull', 0, 926.690, -312.430, -49.710, 5.000, 0, 0, 0, 0, '12219',
                  'pull group 12 (from the rest spot 29.8 yd off)'),
        (1, 19): ('rest', 0, 957.300, -98.900, -63.100, 0.0, 0, 0, 0, 0, '',
                  'rest to the ordinary lines first, on the path point 26.1 yd from group 8 (maro-full7-2138 step 80: the '
                  'rest at 951.7 -84.9, 14-15 yd from the lasher and vines, woke them and the full rest hit its cap at 32 % mana)'),
        (1, 20): ('rest', 0, 957.300, -98.900, -63.100, 0.0, 0, 0, 1048576, 0, '',
                  'rest to the full lines before the pull, 26.1 yd from group 8 (out of its reach)'),
        (2, 12): ('rest', 0, 909.333, -160.267, -59.861, 0.0, 0, 0, 0, 0, '',
                  'rest to the ordinary lines first after the junction vines; the full rest after it then has its own 60 s '
                  '(maro-full7-2138 step 98: the cap ran out at 37 % mana)'),
        (2, 13): ('rest', 0, 909.333, -160.267, -59.861, 0.0, 0, 0, 1048576, 0, '',
                  'rest to the full lines between the junction vines and the west ledge pack'),
        (2, 14): ('pull', 0, 897.529, -193.860, -52.514, 7.300, 0, 0, 0, 0, '12220,12219',
                  'pull west ledge vines'),
    }
    for key, vals in want.items():
        s = rows.get(key)
        if s is None:
            problems.append(f'leg {key[0]} seq {key[1]} is missing')
            continue
        got = (s['kind'], int(s['entry']), round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3),
               round(float(s['radius']), 3), int(s['item']), int(s['param']), int(s['flags']), int(s['timeout_s']),
               str(s['entries']), str(s['comment']))
        if got != vals:
            problems.append(f'leg {key[0]} seq {key[1]} is {got}, want {vals}')

    # Every other step row is the plan without the migration.
    changed = set(want)
    if set(rows) != set(old_rows):
        problems.append(f'the migration adds or drops rows: gone {sorted(set(old_rows) - set(rows))[:4]}, '
                        f'new {sorted(set(rows) - set(old_rows))[:4]}')
    got_other = {k: row_key(s) for k, s in rows.items() if k not in changed}
    want_other = {k: row_key(s) for k, s in old_rows.items() if k not in changed}
    if got_other != want_other:
        bad = sorted(k for k in set(got_other) & set(want_other) if got_other[k] != want_other[k])
        problems.append(f'the migration changed a row other than its nine: {bad[:4]}')

    # Unit rows: leg 0 seq 36's moves to seq 37, leg 2 seq 13's to seq 14, nothing else changes.
    group12 = MARAUDON_GROUP12_UNIT
    want_units = [unit_key(u) for u in old_units if not (int(u['leg']) == 0 and int(u['seq']) == 36) and
                  not (int(u['leg']) == 2 and int(u['seq']) == 13)]
    want_units.append((0, 37, 0, group12[0], group12[1], group12[2], group12[3], 'pack', ''))
    for u in old_units:
        if int(u['leg']) == 2 and int(u['seq']) == 13:
            want_units.append((2, 14, int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                               round(float(u['z']), 3), str(u['role']), str(u['comment'])))
    if sorted(map(str, (unit_key(u) for u in units))) != sorted(map(str, want_units)):
        got_u = sorted(map(str, (unit_key(u) for u in units)))
        problems.append(f'the unit rows differ from the plan without the migration: '
                        f'{sorted(set(got_u) ^ set(map(str, want_units)))[:4]}')

    # Legs stay contiguous; the count header is the replayed plan; the counts are the plan's.
    for leg in {k[0] for k in rows}:
        seqs = sorted(k[1] for k in rows if k[0] == leg)
        if seqs != list(range(len(seqs))):
            problems.append(f'leg {leg} seqs are not 0..{len(seqs) - 1}')
    pulls = sum(1 for s in rows.values() if s['kind'] == 'pull')
    counts = (len({leg for leg, _ in rows}), len(rows), pulls, len(units))
    if counts != (7, 869, 139, 397):
        problems.append(f'the replayed plan is {counts}, want (7, 869, 139, 397)')
    head = header_counts(path, 'maraudon_orange')
    if head != counts:
        problems.append(f'the count header says {head}, the replayed plan is {counts}')

    # Leg 0: the two rests stand on the bypass path point, 38.7 yd from the larva lap and 29.8 yd from group 12.
    _, paths = P.read_spawns(349)
    lap = paths.get(800541270) or []
    if not lap:
        problems.append('path 800541270 is gone from the map 349 path list')
    rest0 = MARAUDON_REST_LEG0
    if rows.get((0, 34)) is not None:
        rest0 = point(rows[(0, 34)])
        if rest0 != MARAUDON_REST_LEG0:
            problems.append(f'leg 0 seq 34 stands at {rest0}, not on the bypass point {MARAUDON_REST_LEG0}')
        near = min((yd2(rest0, n) for n in lap), default=None)
        if near is not None and near < 35.0:
            problems.append(f'leg 0 seq 34 is {near:.1f} yd from the larva lap 800541270 (want 35 or more)')
    for seq, flags in ((35, 0), (36, 1048576)):
        s = rows.get((0, seq))
        if s is None or s['kind'] != 'rest' or int(s['flags']) != flags:
            problems.append(f'leg 0 seq {seq} is not a rest with flags {flags} ({s})')
        elif point(s) != MARAUDON_REST_LEG0:
            problems.append(f'leg 0 seq {seq} stands at {point(s)}, not on {MARAUDON_REST_LEG0}')
    pull0 = rows.get((0, 37))
    if pull0 is None or pull0['kind'] != 'pull':
        problems.append(f'leg 0 seq 37 is not the pull of group 12 ({pull0})')
    else:
        if min((yd2(rest0, u[4:6]) for u in
                [unit_key(x) for x in units if int(x['leg']) == 0 and int(x['seq']) == 37]), default=99.0) < 22.0:
            problems.append(f'leg 0 seq 37 unit is under 22 yd from the rest {rest0}')
        if point(pull0) != (926.690, -312.430, -49.710) or round(float(pull0['radius']), 3) != 5.0 or \
                str(pull0['entries']) != '12219':
            problems.append(f'leg 0 seq 37 is {point(pull0)} radius {pull0["radius"]} entries {pull0["entries"]!r}')
    old_pull = old_rows.get((0, 36))
    seq37_units = [unit_key(u) for u in units if int(u['leg']) == 0 and int(u['seq']) == 37]
    if old_pull is None:
        problems.append('leg 0 seq 36 of the plan without the migration is missing')
    elif seq37_units != [(0, 37, int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                          round(float(u['z']), 3), str(u['role']), str(u['comment']))
                         for u in old_units if int(u['leg']) == 0 and int(u['seq']) == 36]:
        problems.append(f'leg 0 seq 37 units are {seq37_units}, not the old seq 36 row')
    named = sorted((int(u['leg']), int(u['seq'])) for u in units if int(u['leg']) == 0 and int(u['entry']) == group12[0]
                   and (round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3)) == group12[1:])
    if named != [(0, 37)]:
        problems.append(f'the group 12 unit row stands on {named}, not on leg 0 seq 37 only')

    # Leg 1: both rests on the path point, 26.1 yd from the nearest of group 8's four units.
    for seq, flags in ((19, 0), (20, 1048576)):
        s = rows.get((1, seq))
        if s is None or s['kind'] != 'rest' or int(s['flags']) != flags:
            problems.append(f'leg 1 seq {seq} is not a rest with flags {flags} ({s})')
        elif point(s) != MARAUDON_REST_LEG1:
            problems.append(f'leg 1 seq {seq} stands at {point(s)}, not on {MARAUDON_REST_LEG1}')
    g8 = [(round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3))
          for u in units if int(u['leg']) == 1 and int(u['seq']) == 21]
    if len(g8) != 4:
        problems.append(f'group 8 has {len(g8)} unit rows on leg 1 seq 21, want 4')
    near8 = min((yd2(MARAUDON_REST_LEG1, p) for p in g8), default=None)
    if near8 is not None:
        if near8 < 22.0:
            problems.append(f'leg 1 seq 19/20 is {near8:.1f} yd from group 8 (want 22 or more)')
        if not 25.0 <= near8 <= 27.0:
            problems.append(f'leg 1 seq 19/20 is {near8:.1f} yd from group 8, not the 26.1 yd the comment names')

    # Leg 2: an ordinary rest, then the full one, then the west ledge pull with the old seq 13 units.
    s12, s13 = rows.get((2, 12)), rows.get((2, 13))
    if s12 is None or s12['kind'] != 'rest' or int(s12['flags']) != 0:
        problems.append(f'leg 2 seq 12 is not an ordinary rest ({s12})')
    if s13 is None or s13['kind'] != 'rest' or int(s13['flags']) != 1048576:
        problems.append(f'leg 2 seq 13 is not a full rest ({s13})')
    old_pull2 = old_rows.get((2, 13))
    pull2 = rows.get((2, 14))
    if old_pull2 is None or pull2 is None:
        problems.append('leg 2 seq 13 of the plan without the migration or seq 14 is missing')
    else:
        old_key = row_key(old_pull2)
        got_key = row_key(pull2)
        if got_key[2:] != old_key[2:]:
            problems.append(f'leg 2 seq 14 is {got_key[2:]}, not the old seq 13 pull {old_key[2:]}')
        old_units2 = sorted(str((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                                 round(float(u['z']), 3), str(u['role']), str(u['comment'])))
                            for u in old_units if int(u['leg']) == 2 and int(u['seq']) == 13)
        got_units2 = sorted(str((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                                 round(float(u['z']), 3), str(u['role']), str(u['comment'])))
                            for u in units if int(u['leg']) == 2 and int(u['seq']) == 14)
        if got_units2 != old_units2:
            problems.append(f'leg 2 seq 14 units are {got_units2}, not the old seq 13 rows {old_units2}')

    # Both rest points are existing plan points, so no new spot was invented.
    anchors = {(0, 26): MARAUDON_REST_LEG0, (1, 18): MARAUDON_REST_LEG1}
    for key, want_pt in anchors.items():
        s = old_rows.get(key)
        if s is None or point(s) != want_pt:
            problems.append(f'leg {key[0]} seq {key[1]} of the plan without the migration is not the point {want_pt} ({s})')

    text = open(path, encoding='utf-8').read()
    again_rows, again_units = apply_migration(dict(rows), [dict(u) for u in units], text, 'maraudon_orange')
    if {k: row_key(s) for k, s in again_rows.items()} != {k: row_key(s) for k, s in rows.items()} or \
            sorted(map(str, (unit_key(u) for u in again_units))) != sorted(map(str, (unit_key(u) for u in units))):
        problems.append('the migration is not idempotent')
    return problems


def _maraudon_group12_stand_errors(rows, units):
    """The dry stand of group 12's pull (live run maro-full9-1628 step 37): leg 0 seq 36 lies on the dry line between the seq 27
    and seq 28 points, 22-25 yd from the group 12 lasher and 22 yd or more from every segment of the Spewed Larva's closed lap
    800541270; the stand keeps 5 yd off every wet pool rim cell and POOL_RADIUS off POOL_POINT; and the stand's line to the
    lasher and both hops (seq 35 -> seq 36, seq 36 -> seq 38) keep 4 yd or more off every wet rim cell plus 8 yd off POOL_POINT.
    On the plan without the fix the seq 36 rest spot's line to the lasher crosses the pool, so this check fails there."""
    errors = []
    need = ((0, 27), (0, 28), (0, 35), (0, 36), (0, 37), (0, 38))
    if any(k not in rows for k in need):
        return [f'leg 0 is missing one of {need} for the group 12 stand check']

    def pos2(r):
        return (float(r['x']), float(r['y']))

    def seg_dist(p, a, b):
        dx, dy = b[0] - a[0], b[1] - a[1]
        span = dx * dx + dy * dy
        t = 0.0 if span == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / span))
        return math.dist(p, (a[0] + t * dx, a[1] + t * dy))

    def line_min(a, b, cells):
        n = max(1, math.ceil(math.dist(a, b)))
        return min(math.dist((a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n), c)
                   for i in range(n + 1) for c in cells)

    p27, p28, p35, p36, p38 = (pos2(rows[(0, n)]) for n in (27, 28, 35, 36, 38))
    g12 = [pos2(u) for u in units if int(u['leg']) == 0 and int(u['seq']) == 37]
    if len(g12) != 1:
        return [f'{len(g12)} unit rows on leg 0 seq 37, not one']
    off = seg_dist(p36, p27, p28)
    if off > 0.1:
        errors.append(f'leg 0 seq 36 stands {off:.1f} yd off the dry line between seq 27 and seq 28 (want 0.1 or less)')
    near12 = math.dist(p36, g12[0])
    if not 22.0 <= near12 <= 25.0:
        errors.append(f'leg 0 seq 36 is {near12:.1f} yd from the group 12 unit (want 22.0-25.0)')
    _, paths = P.read_spawns(349)
    lap = [(float(n[0]), float(n[1])) for n in (paths.get(800541270) or [])]
    if len(lap) < 2:
        errors.append('path 800541270 is gone from the map 349 path list')
    else:
        near_lap = min(seg_dist(p36, lap[i], lap[(i + 1) % len(lap)]) for i in range(len(lap)))
        if near_lap < 22.0:
            errors.append(f'leg 0 seq 36 is {near_lap:.1f} yd from the larva lap 800541270 (want 22.0 or more)')
    rim = [(wx, wy) for wx, wy, _ in POOL_RIM_WET]
    near_rim = min(math.dist(p36, c) for c in rim)
    if near_rim < 5.0:
        errors.append(f'leg 0 seq 36 is {near_rim:.1f} yd from a wet pool cell (want 5.0 or more)')
    near_point = math.dist(p36, POOL_POINT)
    if near_point < POOL_RADIUS:
        errors.append(f'leg 0 seq 36 is {near_point:.1f} yd from the pool point {POOL_POINT} (want {POOL_RADIUS} or more)')
    rim_min = line_min(p36, g12[0], rim)
    if rim_min < 4.0:
        errors.append(f'the line from leg 0 seq 36 to the group 12 unit passes {rim_min:.1f} yd from a wet pool cell '
                      '(want 4.0 or more)')
    point_min = line_min(p36, g12[0], [POOL_POINT])
    if point_min < 8.0:
        errors.append(f'the line from leg 0 seq 36 to the group 12 unit passes {point_min:.1f} yd from the pool point '
                      f'{POOL_POINT} (want 8.0 or more)')
    for label, a, b in (('seq 35 -> seq 36', p35, p36), ('seq 36 -> seq 38', p36, p38)):
        d = line_min(a, b, rim)
        if d < 4.0:
            errors.append(f'the hop {label} passes {d:.1f} yd from a wet pool cell (want 4.0 or more)')
    return errors


def test_maraudon_orange_group12_stand():
    """Live run maro-full9-1628 step 37: group 12 was pulled from the rest spot 896.9 -313.1 (29.8 yd off) and the lasher ran in
    across the pool; the tank's melee and "tank face away" pushed it into the water (water=1 under=1 swim=1), the fight ended with
    the tank 3.4 yd under at 910.5 -313.8 -53.6, step 38's move was refused ("crosses or ends in liquid") and six bots drowned.

    The migration makes leg 0 seq 35 the full rest and seq 36 a move to the dry stand 907.48 -325.02 on the line between the seq
    27 and 28 points; the pull keeps its row, radius, entries and unit row. The stand and its line to the lasher stay clear of the
    pool (the geometry check below fails on the plan without the file); no step is added or dropped, its count header is the
    replayed plan, and a second run writes the same rows."""
    path = os.path.join(ROOT, 'sql', 'world', MARAUDON_GROUP12_STAND_FIX)
    if not os.path.exists(path):
        return [f'{MARAUDON_GROUP12_STAND_FIX} is missing']
    problems = []
    rows, units = final_plan('maraudon_orange', skip='leg1_rest_off_lasher')
    old_rows, old_units = final_plan('maraudon_orange', skip=('group12_stand', 'leg1_rest_off_lasher'))

    def row_key(s):
        return (int(s['leg']), int(s['seq']), s['kind'], int(s['entry']), round(float(s['x']), 3),
                round(float(s['y']), 3), round(float(s['z']), 3), round(float(s['radius']), 3), int(s['item']),
                int(s['param']), int(s['flags']), int(s['timeout_s']), str(s['entries']), str(s['comment']), int(s['door']))

    def unit_key(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), str(u['role']), str(u['comment']))

    def point(s):
        return (round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3))

    # The migration's own rows, as written.
    want = {
        (0, 35): ('rest', 0, 896.900, -313.100, -48.100, 0.0, 0, 0, 1048576, 0, '',
                  'rest to the full lines before the pull, off the larva lap (maro-full9-1628: the ordinary rest row became '
                  'the move to the group 12 stand)'),
        (0, 36): ('move', 0, 907.480, -325.020, -48.770, 0.0, 0, 0, 0, 0, '',
                  'pull stand south of the pool: 23.0 yd from group 12, 22.7 yd from the larva lap 800541270, on the dry line '
                  'between seq 27 and 28; the line to the lasher keeps 4.7 yd off the deep pool (maro-full9-1628 step 37: '
                  'the pull across the pool ended under water)'),
        (0, 37): ('pull', 0, 926.690, -312.430, -49.710, 5.000, 0, 0, 0, 0, '12219',
                  'pull group 12 (from the stand south of the pool, 23.0 yd off)'),
    }
    for key, vals in want.items():
        s = rows.get(key)
        old = old_rows.get(key)
        if s is None or old is None:
            problems.append(f'leg {key[0]} seq {key[1]} is missing (with or without the migration)')
            continue
        got = (s['kind'], int(s['entry']), round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3),
               round(float(s['radius']), 3), int(s['item']), int(s['param']), int(s['flags']), int(s['timeout_s']),
               str(s['entries']), str(s['comment']))
        if got != vals:
            problems.append(f'leg {key[0]} seq {key[1]} is {got}, want {vals}')
        if int(s['door']) != int(old['door']):
            problems.append(f'leg {key[0]} seq {key[1]} door {s["door"]} differs from the plan without the migration ({old["door"]})')

    # Every other step row and every unit row is the plan without the migration.
    changed = set(want)
    if set(rows) != set(old_rows):
        problems.append(f'the migration adds or drops rows: gone {sorted(set(old_rows) - set(rows))[:4]}, '
                        f'new {sorted(set(rows) - set(old_rows))[:4]}')
    got_other = {k: row_key(s) for k, s in rows.items() if k not in changed}
    want_other = {k: row_key(s) for k, s in old_rows.items() if k not in changed}
    if got_other != want_other:
        bad = sorted(k for k in set(got_other) & set(want_other) if got_other[k] != want_other[k])
        problems.append(f'the migration changed a row other than its three: {bad[:4]}')
    if sorted(map(str, (unit_key(u) for u in units))) != sorted(map(str, (unit_key(u) for u in old_units))):
        problems.append('the unit rows differ from the plan without the migration')

    # Legs stay contiguous; the count header is the replayed plan; the counts are the plan's.
    for leg in {k[0] for k in rows}:
        seqs = sorted(k[1] for k in rows if k[0] == leg)
        if seqs != list(range(len(seqs))):
            problems.append(f'leg {leg} seqs are not 0..{len(seqs) - 1}')
    pulls = sum(1 for s in rows.values() if s['kind'] == 'pull')
    counts = (len({leg for leg, _ in rows}), len(rows), pulls, len(units))
    if counts != (7, 869, 139, 397):
        problems.append(f'the replayed plan is {counts}, want (7, 869, 139, 397)')
    head = header_counts(path, 'maraudon_orange')
    if head != counts:
        problems.append(f'the count header says {head}, the replayed plan is {counts}')

    # The three rows: a full rest at the bypass point, the move to the stand, then the pull on its one unchanged unit row.
    rest = rows.get((0, 35))
    if rest is None or rest['kind'] != 'rest' or int(rest['flags']) != 1048576 or point(rest) != MARAUDON_REST_LEG0:
        problems.append(f'leg 0 seq 35 is not the full rest on {MARAUDON_REST_LEG0} ({rest})')
    stand = rows.get((0, 36))
    if stand is None or stand['kind'] != 'move' or point(stand) != MARAUDON_GROUP12_STAND:
        problems.append(f'leg 0 seq 36 is not a move on the stand {MARAUDON_GROUP12_STAND} ({stand})')
    pull = rows.get((0, 37))
    if pull is None or pull['kind'] != 'pull' or str(pull['comment']) != 'pull group 12 (from the stand south of the pool, 23.0 yd off)':
        problems.append(f'leg 0 seq 37 is not the group 12 pull ({pull})')
    seq37_units = [unit_key(u) for u in units if int(u['leg']) == 0 and int(u['seq']) == 37]
    old_seq37_units = [unit_key(u) for u in old_units if int(u['leg']) == 0 and int(u['seq']) == 37]
    if len(seq37_units) != 1 or seq37_units != old_seq37_units:
        problems.append(f'leg 0 seq 37 units are {seq37_units}, not its one unchanged unit row {old_seq37_units}')
    before = rows.get((0, 36))
    if before is None or before['kind'] != 'move':
        problems.append('the row right before pull group 12 (leg 0 seq 36) is not a move')

    # The stand's geometry, and the proof that the old rest spot's line to the lasher crosses the pool.
    problems.extend(_maraudon_group12_stand_errors(rows, units))
    old_errors = _maraudon_group12_stand_errors(old_rows, old_units)
    if not any('line from leg 0 seq 36' in e for e in old_errors):
        problems.append(f'the geometry check does not fail on the plan without the migration: {old_errors[:3]}')

    text = open(path, encoding='utf-8').read()
    again_rows, again_units = apply_migration(dict(rows), [dict(u) for u in units], text, 'maraudon_orange')
    if {k: row_key(s) for k, s in again_rows.items()} != {k: row_key(s) for k, s in rows.items()} or \
            sorted(map(str, (unit_key(u) for u in again_units))) != sorted(map(str, (unit_key(u) for u in units))):
        problems.append('the migration is not idempotent')
    return problems


def _maraudon_leg1_rest_errors(rows, units):
    """Every pack and lane alive at leg 1's full rest before group 1 (live run maro-s1-0718 step 69), each with its distance.

    The rest is leg 1's first full rest (flag 1048576). A spawn is alive there when its entry is a unit-row entry of this plan and
    no pull or boss row before the rest holds a unit row on it (same entry, within MARAUDON_LEG1_UNIT_SPAWN_YD), and its patrol lap
    is alive with it. A pack must stay MARAUDON_LEG1_REST_YD off the rest point (2D, on the rest's storey), every segment of a
    living closed lap the same. Read from the plan's unit rows, spawns-map349.tsv and paths-map349.tsv, never from literals."""
    rests = sorted(k for k in rows if k[0] == 1 and rows[k]['kind'] == 'rest' and int(rows[k]['flags']) & 1048576)
    if not rests:
        return ['leg 1 has no full rest']
    q = rests[0]
    r = rows[q]
    if not any(rows.get((1, q[1] + n), {}).get('kind') == 'pull' for n in (1, 2)):
        return [f'the leg 1 full rest at seq {q[1]} is not right before a pull row']
    p2 = (float(r['x']), float(r['y']))
    pz = float(r['z'])
    spawns, paths = P.read_spawns(349)
    entries = {int(u['entry']) for u in units}
    killed = {}
    for u in units:
        k = (int(u['leg']), int(u['seq']))
        if k >= q or rows[k]['kind'] not in ('pull', 'boss'):
            continue
        killed.setdefault(int(u['entry']), []).append((float(u['x']), float(u['y']), float(u['z'])))
    alive = [s for s in spawns
             if s['entry'] in entries and s['guid'] < PC.POOL_GUID
             and not any(math.dist((s['x'], s['y'], s['z']), b) <= MARAUDON_LEG1_UNIT_SPAWN_YD
                         for b in killed.get(s['entry'], ()))]
    errors = []
    for s in alive:
        if s['path'] in paths or abs(s['z'] - pz) > 8.0:
            continue                     # a patroller is its lap, checked below; a spawn on another storey is out of the rest's floor
        d = math.hypot(s['x'] - p2[0], s['y'] - p2[1])
        if d < MARAUDON_LEG1_REST_YD:
            errors.append(f'leg 1 seq {q[1]} rest: {d:.1f} yd from the living pack spawn {s["guid"]} (entry {s["entry"]} at '
                          f'{s["x"]:.3f} {s["y"]:.3f} {s["z"]:.3f}) (want {MARAUDON_LEG1_REST_YD:.0f} or more)')
    for pid in sorted(paths):
        if not any(s['path'] == pid for s in alive):
            continue
        pts = [(float(n[0]), float(n[1]), float(n[2])) for n in paths[pid]]
        segs = list(zip(pts, pts[1:])) + ([(pts[-1], pts[0])] if len(pts) > 1 else [])
        best = min(PC._seg_point_z((p2[0], p2[1], pz), a, b, 8.0) for a, b in segs)
        if best < MARAUDON_LEG1_REST_YD:
            errors.append(f'leg 1 seq {q[1]} rest: {best:.1f} yd from the living patrol lap {pid} '
                          f'(want {MARAUDON_LEG1_REST_YD:.0f} or more)')
    return errors


def test_maraudon_orange_leg1_rest_off_lasher():
    """Live run maro-s1-0718 step 69: the full rest on leg 1's stand, 16.9 yd from the wandering lasher, drew the lasher by
    itself; its flight drifted east and brought group 0's Constrictor Vines and the sister pair, and priest, mage, rogue and
    hunter died 9 s into the rest. maro-full6 and maro-full9 rested in the same row without the lasher coming, but their pull
    of it (the row after the rest) took the vines and the sisters too and was won.

    The migration makes leg 1 seq 8 that full rest at the seq 6 stand 950.0 -185.0 (40.4 yd from the lasher) and seq 9 the move to
    931.0 -158.0 right before the lasher's pull; nothing else changes. Every living pack and lane stays 22 yd off the rest point
    (the check below fails on the plan without the file), no step is added or dropped, the count header is the replayed plan, and a
    second run writes the same rows."""
    path = os.path.join(ROOT, 'sql', 'world', MARAUDON_LEG1_REST_FIX)
    if not os.path.exists(path):
        return [f'{MARAUDON_LEG1_REST_FIX} is missing']
    problems = []
    rows, units = final_plan('maraudon_orange')
    old_rows, old_units = final_plan('maraudon_orange', skip='leg1_rest_off_lasher')

    def row_key(s):
        return (int(s['leg']), int(s['seq']), s['kind'], int(s['entry']), round(float(s['x']), 3),
                round(float(s['y']), 3), round(float(s['z']), 3), round(float(s['radius']), 3), int(s['item']),
                int(s['param']), int(s['flags']), int(s['timeout_s']), str(s['entries']), str(s['comment']), int(s['door']))

    def unit_key(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), str(u['role']), str(u['comment']))

    def point(s):
        return (round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3))

    # The migration's own rows, as written.
    want = {
        (1, 8): ('rest', 0, 950.000, -185.000, -63.330, 0.0, 0, 0, 1048576, 0, '',
                 'rest to the full lines at the group 3 stand, 40.4 yd from the wandering lasher 20054449 (maro-s1-0718 step 69: '
                 'the rest on the stand 16.9 yd from it drew the lasher, its flight brought group 0 and the sisters, 4 deaths)'),
        (1, 9): ('move', 0, 931.000, -158.000, -60.870, 0.0, 0, 0, 0, 0, '',
                 "pull stand (walked to right before the pull; the full rest is the row before, off the lasher's wander reach)"),
    }
    for key, vals in want.items():
        s = rows.get(key)
        old = old_rows.get(key)
        if s is None or old is None:
            problems.append(f'leg {key[0]} seq {key[1]} is missing (with or without the migration)')
            continue
        got = (s['kind'], int(s['entry']), round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3),
               round(float(s['radius']), 3), int(s['item']), int(s['param']), int(s['flags']), int(s['timeout_s']),
               str(s['entries']), str(s['comment']))
        if got != vals:
            problems.append(f'leg {key[0]} seq {key[1]} is {got}, want {vals}')
        if int(s['door']) != int(old['door']):
            problems.append(f'leg {key[0]} seq {key[1]} door {s["door"]} differs from the plan without the migration '
                            f'({old["door"]})')

    # Every other step row and every unit row is the plan without the migration.
    changed = set(want)
    if set(rows) != set(old_rows):
        problems.append(f'the migration adds or drops rows: gone {sorted(set(old_rows) - set(rows))[:4]}, '
                        f'new {sorted(set(rows) - set(old_rows))[:4]}')
    got_other = {k: row_key(s) for k, s in rows.items() if k not in changed}
    want_other = {k: row_key(s) for k, s in old_rows.items() if k not in changed}
    if got_other != want_other:
        bad = sorted(k for k in set(got_other) & set(want_other) if got_other[k] != want_other[k])
        problems.append(f'the migration changed a row other than its two: {bad[:4]}')
    if sorted(map(str, (unit_key(u) for u in units))) != sorted(map(str, (unit_key(u) for u in old_units))):
        problems.append('the unit rows differ from the plan without the migration')

    # Legs stay contiguous; the count header is the replayed plan; the counts are the plan's.
    for leg in {k[0] for k in rows}:
        seqs = sorted(k[1] for k in rows if k[0] == leg)
        if seqs != list(range(len(seqs))):
            problems.append(f'leg {leg} seqs are not 0..{len(seqs) - 1}')
    pulls = sum(1 for s in rows.values() if s['kind'] == 'pull')
    counts = (len({leg for leg, _ in rows}), len(rows), pulls, len(units))
    if counts != (7, 869, 139, 397):
        problems.append(f'the replayed plan is {counts}, want (7, 869, 139, 397)')
    head = header_counts(path, 'maraudon_orange')
    if head != counts:
        problems.append(f'the count header says {head}, the replayed plan is {counts}')

    # The swap: the full rest at the group 3 stand, the walk row right before the lasher's pull, group 3's pull right before it.
    rest = rows.get((1, 8))
    if rest is None or rest['kind'] != 'rest' or int(rest['flags']) != 1048576 or point(rest) != MARAUDON_LEG1_REST:
        problems.append(f'leg 1 seq 8 is not the full rest on {MARAUDON_LEG1_REST} ({rest})')
    stand = rows.get((1, 9))
    if stand is None or stand['kind'] != 'move' or int(stand['flags']) != 0 or \
            point(stand) != (931.000, -158.000, -60.870):
        problems.append(f'leg 1 seq 9 is not the plain move on 931.0 -158.0 -60.87 ({stand})')
    before = sorted(k for k in rows if k[0] == 1 and k[1] < 10)
    if not before or before[-1] != (1, 9) or rows.get((1, 10), {}).get('kind') != 'pull':
        problems.append('leg 1 seq 9 is not the row right before the seq 10 pull')
    pulls_before = [k for k in sorted(rows) if k[0] == 1 and k[1] < 8 and rows[k]['kind'] == 'pull']
    if not pulls_before or pulls_before[-1] != (1, 7):
        problems.append('leg 1 seq 7 (pull group 3) is not the pull right before the seq 8 rest')

    # The rest point's clearance, and the proof that the old rest point's fails.
    problems.extend(_maraudon_leg1_rest_errors(rows, units))
    old_errors = _maraudon_leg1_rest_errors(old_rows, old_units)
    if not any('20054449' in e and '16.9' in e for e in old_errors):
        problems.append('the pack check does not fail on the plan without the migration at 16.9 yd from the lasher 20054449: '
                        f'{old_errors[:3]}')
    if not any('800543270' in e and '12.8' in e for e in old_errors):
        problems.append("the lane check does not fail on the plan without the migration at 12.8 yd from the sisters' lap "
                        f'800543270: {old_errors[:3]}')

    text = open(path, encoding='utf-8').read()
    again_rows, again_units = apply_migration(dict(rows), [dict(u) for u in units], text, 'maraudon_orange')
    if {k: row_key(s) for k, s in again_rows.items()} != {k: row_key(s) for k, s in rows.items()} or \
            sorted(map(str, (unit_key(u) for u in again_units))) != sorted(map(str, (unit_key(u) for u in units))):
        problems.append('the migration is not idempotent')
    return problems


# TBF #977: the fourth and fifth live Zul'Farrak runs wiped the party in wave 1 of the pyramid event (step 257).
# ForeverCore's classic_instance_zulfarrak sends the wave up the ramp to these points (SendAddsUpStairs: x 1880-1890, y 1274, z 42),
# in groups of 2, 3, 4 ... every 10 s, and the freed crew of Sergeant Bly walks to the points below (classic_go_troll_cage).
ZF_ARRIVAL = (1887.0, 1274.0, 42.0)            # the arrival strip's nearest point to the dais (x 1880-1890)
ZF_ARRIVAL_STRIP_X = (1880.0, 1890.0)
ZF_CREW = [(1887.17, 1263.72), (1890.76, 1265.82), (1883.3, 1272.53), (1883.87, 1263.49), (1886.48, 1272.76)]
ZF_RAMP_HEAD_Y = 1266.0        # the ramp (z below 41) ends here (map 209's tiles); the landing (z 42) lies north of it
ZF_EVENT_HOLDS = ((12, 17), (13, 0))
ZF_HOLD_MAX_RADIUS = 16.0      # a hold reads and idle-pulls (kHoldIdlePullMs) every awake unit of the row inside its radius


def test_zulfarrak_stairs_event():
    """TBF #977: the two holds of the pyramid event stand on the dais' foot behind Bly's crew, and their circle ends on the
    landing: no point of it on the ramp, so the hold never pulls the party down the ramp into the wave (the wipe of zf-3 and
    zf-4: five deaths at z 22-41 on the ramp, 20-38 yd from the old spot (1887 1274 42) with radius 30). The spot is on the
    navmesh (the offline probe's list), the two holds share it, and the migration changes nothing but their spot, radius and
    comment."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', '2026_12_07_01_tortoisebots_plan_zulfarrak_stairs_event.sql')
    if not os.path.exists(path):
        return [f'{os.path.basename(path)} is missing']
    text = open(path, encoding='utf-8').read()
    # The rows as #977 left them: the crew-guard migration (TBF #1055) moved the holds again, test_zulfarrak_crew_guard holds that design.
    before, rows = zf_final_rows(skip=('crew_guard',))
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the event migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != set(ZF_EVENT_HOLDS):
        problems.append(f'the event migration writes rows {sorted(touched)}, not {sorted(ZF_EVENT_HOLDS)}')
    once = zf_apply_updates(rows, text)
    if zf_apply_updates(once, text) != once or any(
            {c: v for c, v in once[k].items() if c != 'comment'} != {c: v for c, v in rows[k].items() if c != 'comment'}
            for k in rows):
        problems.append('the event migration is not idempotent')
    probe = []
    for line in open(ZF_MESH_POINTS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        probe.append((kind, (float(x), float(y), float(z)), float(off)))
    spots = set()
    for key in ZF_EVENT_HOLDS:
        r = rows[key]
        name = f'leg {key[0]} seq {key[1]}'
        if r['kind'] != 'hold' or int(r['flags']) != ZF_DONE_DATA | ZF_AT_LEAST:
            problems.append(f'{name} is no longer the data hold (kind {r["kind"]}, flags {r["flags"]})')
            continue
        x, y, z = zf_xyz(r)
        radius = float(r['radius'])
        spots.add((x, y, z))
        if not 0 < radius <= ZF_HOLD_MAX_RADIUS:
            problems.append(f'{name} radius {radius:g} is over {ZF_HOLD_MAX_RADIUS:g} yd: the hold would read and pull the ramp')
        if y - radius < ZF_RAMP_HEAD_Y:
            problems.append(f'{name}: its circle (y {y - radius:.1f} and up) reaches the ramp (head at y {ZF_RAMP_HEAD_Y:g})')
        # behind the crew and clear of the arrival strip: every crew point is south of the spot, the strip at least 8 yd off.
        if any(cy >= y for _cx, cy in ZF_CREW):
            problems.append(f'{name}: the spot is not north of Bly\'s crew (they stand at y 1263-1273)')
        near = math.dist((x, y), (min(max(x, ZF_ARRIVAL_STRIP_X[0]), ZF_ARRIVAL_STRIP_X[1]), ZF_ARRIVAL[1]))
        if near < 8.0:
            problems.append(f'{name}: the spot is {near:.1f} yd from the wave\'s arrival strip (under 8)')
        listed = [e for e in probe if e[0] == 'hold' and all(abs(a - b) <= 0.0015 for a, b in zip(e[1], (x, y, z)))]
        if not listed or max(e[2] for e in listed) > 0.5:
            problems.append(f'{name} {(x, y, z)} is not on the navmesh list as a hold point (over 0.5 yd off the mesh, or not probed)')
        old = zf_xyz(before[key])
        if (x, y, z) == old and radius == float(before[key]['radius']):
            problems.append(f'{name} is unchanged')
    if len(spots) > 1:
        problems.append(f'the two event holds stand on different spots: {sorted(spots)}')
    # The run leader reads these holds out to 30 yd and pulls a unit beyond the radius after the data stood still for
    # kHoldSweepMs (HoldSweeps): the row that waits for wave 3 must not time out before a sweep could run and fight.
    header = open(os.path.join(os.path.dirname(ROOT), 'runtime', 'DungeonRunPolicy.h'), encoding='utf-8').read()
    m = re.search(r"constexpr std::uint32_t kHoldSweepMs = (\d+);", header)
    if not m:
        problems.append('runtime/DungeonRunPolicy.h has no kHoldSweepMs (the straggler sweep of the data holds)')
    else:
        sweep_s = int(m.group(1)) // 1000
        for key in ZF_EVENT_HOLDS:
            wave = rows[key]
            if int(wave['timeout_s']) < 2 * sweep_s:
                problems.append(f'leg {key[0]} seq {key[1]} times out after {wave["timeout_s"]} s, under twice the {sweep_s} s straggler sweep')
            # zf-10: wave 1's and wave 2's stragglers each wait out a sweep (120 s, or 240 s for a walk) with the data flat; the row that
            # waits for wave 3 must outlast both, with the fights between them (2026_12_08_00 raises it to 1200 s).
            if key == (13, 0) and int(wave['timeout_s']) < 10 * sweep_s:
                problems.append(f'leg 13 seq 0 times out after {wave["timeout_s"]} s, under ten times the {sweep_s} s sweep: two straggler sweeps and the waves do not fit')
            if not str(wave['entries']).strip():
                problems.append(f'leg {key[0]} seq {key[1]} lists no wave units: the sweep needs the hold\'s entries')
    return problems


ZF_WEEGLI_WAIT = os.path.join(ROOT, 'sql', 'world', '2026_12_09_00_tortoisebots_plan_zulfarrak_weegli_wait.sql')
ZF_WAIT_FOR_NPC = 4194304        # ai::kPlanFlagWaitForNpc (ai/playerbot/DungeonPlanPolicy.h)


def test_zulfarrak_weegli_wait():
    """TBF #1008 (zf-13 step 263): Weegli Blastfuse (7607) walks to the gossip row's point only when the pyramid phase reads 8,
    the same second the run's order searched 40 yd around the bot. The gossip row carries kPlanFlagWaitForNpc and a timeout that
    outlasts his walk (28 yd at a walk is about 12 s; 90 s is the margin), and the migration changes that one row only."""
    problems = []
    if not os.path.exists(ZF_WEEGLI_WAIT):
        return [f'{os.path.basename(ZF_WEEGLI_WAIT)} is missing']
    text = open(ZF_WEEGLI_WAIT, encoding='utf-8').read()
    before, rows = zf_final_rows()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the Weegli migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != {(15, 2)}:
        problems.append(f'the Weegli migration writes rows {sorted(touched)}, not leg 15 seq 2')
    if zf_apply_updates(rows, text) != rows:
        problems.append('the Weegli migration is not idempotent')
    row = rows[(15, 2)]
    if row['kind'] != 'gossip' or int(row['entry']) != 7607:
        problems.append(f'leg 15 seq 2 is no longer Weegli\'s gossip (kind {row["kind"]}, entry {row["entry"]})')
    if not int(row['flags']) & ZF_WAIT_FOR_NPC:
        problems.append('Weegli\'s gossip row does not carry the wait-for-npc flag 4194304: a no-npc answer in the second the event ends pauses the run')
    if int(row['timeout_s']) < 60:
        problems.append(f'Weegli\'s gossip waits only {row["timeout_s"]} s for him (under 60)')
    if int(before[(15, 2)]['flags']) & ZF_WAIT_FOR_NPC:
        problems.append('the plan file already carried the flag: the migration changes nothing')
    for m in re.finditer(r"`comment` = '((?:[^']|'')*)'", text):
        if len(m.group(1).replace("''", "'")) > 255:
            problems.append('a comment of the Weegli migration is over 255 characters')
    header = open(os.path.join(os.path.dirname(ROOT), 'ai', 'playerbot', 'DungeonPlanPolicy.h'), encoding='utf-8').read()
    if not re.search(rf"kPlanFlagWaitForNpc = {ZF_WAIT_FOR_NPC};", header):
        problems.append('ai/playerbot/DungeonPlanPolicy.h has no kPlanFlagWaitForNpc = 4194304')
    return problems


ZF_QUEST_ONLY_CHESTS = os.path.join(ROOT, 'sql', 'world', '2026_12_09_01_tortoisebots_plan_zulfarrak_quest_only_chests.sql')
ZF_QUEST_ONLY_OK = 8388608       # ai::kPlanFlagQuestOnlyOk (ai/playerbot/DungeonPlanPolicy.h)
ZF_GONE_IS_DONE = 256


def test_zulfarrak_quest_only_chests():
    """TBF #1008 round 5: the run acts on a quest-only refusal only for a row the plan attests. Every chest step of leg 11 (entry 128403)
    carries the flag next to flag 256 and no item, no other loot row carries it, and the migration writes those 31 rows only."""
    problems = []
    if not os.path.exists(ZF_QUEST_ONLY_CHESTS):
        return [f'{os.path.basename(ZF_QUEST_ONLY_CHESTS)} is missing']
    text = open(ZF_QUEST_ONLY_CHESTS, encoding='utf-8').read()
    before, rows = zf_final_rows()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the quest-only migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    if zf_apply_updates(rows, text) != rows:
        problems.append('the quest-only migration is not idempotent')
    chests = {k for k, v in before.items() if v['kind'] == 'loot' and int(v['entry']) == 128403}
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != chests or len(chests) != 31:
        problems.append(f'the quest-only migration writes {len(touched)} rows, the plan has {len(chests)} chest steps (31 expected)')
    for key, row in rows.items():
        flagged = bool(int(row['flags']) & ZF_QUEST_ONLY_OK)
        if key in chests:
            if not flagged or not int(row['flags']) & ZF_GONE_IS_DONE or int(row['item']) != 0:
                problems.append(f'chest step leg {key[0]} seq {key[1]} lacks flag 8388608 with 256, or names an item (flags {row["flags"]}, item {row["item"]})')
        elif flagged:
            problems.append(f'leg {key[0]} seq {key[1]} carries the quest-only flag but is no chest step of entry 128403')
    header = open(os.path.join(os.path.dirname(ROOT), 'ai', 'playerbot', 'DungeonPlanPolicy.h'), encoding='utf-8').read()
    if not re.search(rf"kPlanFlagQuestOnlyOk = {ZF_QUEST_ONLY_OK};", header):
        problems.append('ai/playerbot/DungeonPlanPolicy.h has no kPlanFlagQuestOnlyOk = 8388608')
    return problems


ZF_CREW_GUARD_FLAG = 33554432     # ai::kPlanFlagCrewGuard
ZF_KEY_NPC = 7607                # Weegli Blastfuse: only he opens the End Door, and he respawns in 5 h (18000 s)
ZF_CREW_GUARD_SQL = os.path.join(ROOT, 'sql', 'world', '2026_12_09_02_tortoisebots_plan_zulfarrak_crew_guard.sql')
ZF_CREW_MAX_YD = 10.0            # the spot stands within this of every crew point: the party stands with the crew
ZF_CREW_HOLD_RADIUS = 10.0       # the hold's idle pull reaches the ramp's top, never its foot
ZF_CREW_MAX_RAMP_YD = 8.0        # the circle may reach this far down the ramp from its head (zf-3, zf-4: radius 30 reached 38 yd down)


def test_zulfarrak_crew_guard():
    """TBF #1055: the pyramid event's two holds stand with Bly's crew at the ramp head and defend it. Weegli (7607, a member of the
    crew) must live for the End Door: zf-16 held the dais' foot behind the crew and the crew died alone. The rows carry the crew-guard
    flag and the key NPC, stand within reach of every crew point on the navmesh, keep a radius that cannot walk the party down the
    ramp, and the migration changes nothing but spot, radius, flags, item and comment."""
    problems = []
    if not os.path.exists(ZF_CREW_GUARD_SQL):
        return [f'{os.path.basename(ZF_CREW_GUARD_SQL)} is missing']
    text = open(ZF_CREW_GUARD_SQL, encoding='utf-8').read()
    before, rows = zf_final_rows(skip=('crew_guard',))
    _plan, final = zf_final_rows()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the crew-guard migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != set(ZF_EVENT_HOLDS):
        problems.append(f'the crew-guard migration writes rows {sorted(touched)}, not {sorted(ZF_EVENT_HOLDS)}')
    if zf_apply_updates(final, text) != final:
        problems.append('the crew-guard migration is not idempotent')
    for stmt in re.findall(r"UPDATE `ai_dungeon_step` SET (.*?)\s+WHERE", text, re.S):
        cols = set(re.findall(r"`(\w+)` =", stmt))
        if cols - {'x', 'y', 'z', 'radius', 'flags', 'item', 'comment'}:
            problems.append(f'the crew-guard migration writes columns beyond spot, radius, flags, item and comment: {sorted(cols)}')
    for comment in re.findall(r"`comment` = '((?:[^']|'')*)'", text):
        if len(comment.replace("''", "'")) > 255:
            problems.append('a crew-guard comment is over 255 characters')
    probe = []
    for line in open(ZF_MESH_POINTS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        probe.append((int(leg), int(seq), kind, (float(x), float(y), float(z)), float(off)))
    spots = set()
    for key in ZF_EVENT_HOLDS:
        r, old = final[key], rows[key]
        name = f'leg {key[0]} seq {key[1]}'
        flags = int(r['flags'])
        if r['kind'] != 'hold' or flags != ZF_DONE_DATA | ZF_AT_LEAST | ZF_CREW_GUARD_FLAG:
            problems.append(f'{name} is not the data hold with the crew-guard flag (kind {r["kind"]}, flags {flags})')
        if int(r['item']) != ZF_KEY_NPC:
            problems.append(f'{name} names key NPC {r["item"]}, not Weegli {ZF_KEY_NPC}')
        if str(r['entries']) != str(old['entries']) or int(r['timeout_s']) != int(old['timeout_s']):
            problems.append(f'{name}: the crew-guard migration changed the hold\'s units or ceiling')
        x, y, z = zf_xyz(r)
        radius = float(r['radius'])
        spots.add((x, y, z))
        if not 0 < radius <= ZF_CREW_HOLD_RADIUS:
            problems.append(f'{name} radius {radius:g} is over {ZF_CREW_HOLD_RADIUS:g} yd: the idle pull would walk the party down the ramp')
        if y - radius < ZF_RAMP_HEAD_Y - ZF_CREW_MAX_RAMP_YD:
            problems.append(f'{name}: its circle (y {y - radius:.1f} and up) reaches more than {ZF_CREW_MAX_RAMP_YD:g} yd down the ramp (head at y {ZF_RAMP_HEAD_Y:g})')
        far = [c for c in ZF_CREW if math.dist((x, y), c) > ZF_CREW_MAX_YD]
        if far:
            problems.append(f'{name}: the spot is over {ZF_CREW_MAX_YD:g} yd from crew point(s) {far}: the party would not stand with the crew')
        listed = [e for e in probe if e[2] == 'hold' and all(abs(a - b) <= 0.0015 for a, b in zip(e[3], (x, y, z)))]
        if not listed or max(e[4] for e in listed) > 0.5:
            problems.append(f'{name} {(x, y, z)} is not on the navmesh list as a hold point (over 0.5 yd off the mesh, or not probed)')
        if (x, y, z) == zf_xyz(old):
            problems.append(f'{name} did not move')
    if len(spots) > 1:
        problems.append(f'the two event holds stand on different spots: {sorted(spots)}')
    # The rows act only with the run leader's crew-guard code (the run PR of #1055): without it the party would stand at the ramp head
    # with no defence of the crew and no early stop for Weegli's death. The plan must not land before it.
    header = open(os.path.join(os.path.dirname(ROOT), 'ai', 'playerbot', 'DungeonPlanPolicy.h'), encoding='utf-8').read()
    runner = open(os.path.join(os.path.dirname(ROOT), 'runtime', 'DungeonRunPolicy.h'), encoding='utf-8').read()
    if f'kPlanFlagCrewGuard = {ZF_CREW_GUARD_FLAG};' not in header or 'inline bool KeyNpcTick(' not in runner:
        problems.append('the run leader has no crew-guard flag or key-NPC stop yet (the run PR of #1055 must merge before these rows)')
    # Weegli must stand in the plan as the door's gossip NPC after the holds: the run's key-NPC read ends at that row.
    gossip = [k for k, r in final.items() if r['kind'] == 'gossip' and int(r['entry']) == ZF_KEY_NPC]
    if not gossip or min(gossip) <= max(ZF_EVENT_HOLDS):
        problems.append(f'no gossip row of Weegli {ZF_KEY_NPC} after the holds: {gossip}')
    return problems


def sql_row_strings(row):
    """One VALUES row's items in order: the string literals unquoted (a doubled quote is one), None for every other item
    (numbers, NULL, expressions)."""
    out, i, n = [], 0, len(row)
    while i < n:
        while i < n and row[i] in ' ,':
            i += 1
        if i >= n:
            break
        if row[i] == "'":
            i += 1
            buf = []
            while i < n:
                if row[i] == "'" and i + 1 < n and row[i + 1] == "'":
                    buf.append("'")
                    i += 2
                elif row[i] == "'":
                    i += 1
                    break
                else:
                    buf.append(row[i])
                    i += 1
            out.append(''.join(buf))
        else:
            depth = 0
            while i < n and not (row[i] == ',' and depth == 0):
                depth += (row[i] == '(') - (row[i] == ')')
                i += 1
            out.append(None)
    return out


def world_varchar_widths():
    """{(table, column): n} for every `varchar(n)` column of every CREATE TABLE in forever/sql/world (the table definitions)."""
    widths = {}
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*.sql'))):
        text = open(path, encoding='utf-8').read()
        for m in re.finditer(r"CREATE TABLE(?: IF NOT EXISTS)? `(\w+)` \((.*?)\n\)", text, re.S):
            for c in re.finditer(r"^\s*`(\w+)` varchar\((\d+)\)", m.group(2), re.M):
                widths[(m.group(1), c.group(1))] = int(c.group(2))
    return widths


def test_plan_migration_strings_fit_their_columns():
    """Every plan migration (every file in forever/sql/world that writes an ai_dungeon_* or ai_boss_* table) writes only strings
    that fit their varchar column: the INSERT rows and the UPDATE ... SET `col` = '...' values. A comment of 313 characters in
    a varchar(255) column made the world database update fail (TBF #977, zf-5 could not start). Lengths are the table
    definitions' own (the CREATE TABLE statements in the same folder)."""
    problems = []
    widths = world_varchar_widths()
    if ('ai_dungeon_step', 'comment') not in widths:
        return ['the ai_dungeon_step table definition is not in forever/sql/world']
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*.sql'))):
        text = open(path, encoding='utf-8').read()
        name = os.path.basename(path)
        for m in re.finditer(r"INSERT (?:IGNORE )?INTO `(ai_dungeon\w*|ai_boss\w*)` \(([^)]*)\) VALUES\n(.*?)(?:;\n|\nON DUPLICATE)",
                             text, re.S):
            table = m.group(1)
            cols = [c.strip(' `') for c in m.group(2).split(',')]
            for line in m.group(3).split('\n'):
                line = line.strip().rstrip(',')
                if not line.startswith('('):
                    continue
                for col, val in zip(cols, sql_row_strings(line[1:-1])):
                    n = widths.get((table, col))
                    if n is not None and val is not None and len(val) > n:
                        problems.append(f"{name}: {table}.{col} is {len(val)} characters, the column holds {n}: {line[:60]}")
        for m in re.finditer(r"UPDATE `(ai_dungeon\w*|ai_boss\w*)` SET (.*?)\s+WHERE (.*?);\n", text, re.S):
            table = m.group(1)
            for c in re.finditer(r"`(\w+)` = '((?:[^']|'')*)'", m.group(2)):
                val = c.group(2).replace("''", "'")
                n = widths.get((table, c.group(1)))
                if n is not None and len(val) > n:
                    problems.append(f"{name}: UPDATE {table}.{c.group(1)} is {len(val)} characters, the column holds {n}: "
                                    f"{m.group(3)[:70]}")
    return problems


PLAN_POLICY_HEADER = os.path.join(os.path.dirname(ROOT), 'ai', 'playerbot', 'DungeonPlanPolicy.h')


def plan_timeout_limits():
    """(kPlanMaxTimeoutS, kPlanMaxHoldTimeoutS) as the loader reads them (ai/playerbot/DungeonPlanPolicy.h), or None."""
    header = open(PLAN_POLICY_HEADER, encoding='utf-8').read()
    limits = {}
    for name in ('kPlanMaxTimeoutS', 'kPlanMaxHoldTimeoutS'):
        m = re.search(rf"\b{name}\s*=\s*(\d+)\s*;", header)
        if not m:
            return None
        limits[name] = int(m.group(1))
    return limits


def test_final_plans_have_loadable_timeouts():
    """Every shipped plan as it loads after all its migrations (final_plan) passes NormalizePlanStep's timeout check: a row of a
    kind other than hold has timeout_s of kPlanMaxTimeoutS or less, a hold row kPlanMaxHoldTimeoutS or less, and an open_proof row
    0 (any timeout_s on it is refused). A row over its limit is BadTimeout and is skipped by the loader, so the plan loads short of
    it: the larva's wait_clear at 750 s never ran in the maro-rest25 run. The two limits are read from DungeonPlanPolicy.h, never
    repeated here. A plan the overlay cannot replay fails this test by name instead of being skipped."""
    limits = plan_timeout_limits()
    if limits is None:
        return [f'{PLAN_POLICY_HEADER}: kPlanMaxTimeoutS or kPlanMaxHoldTimeoutS is not a plain constant']
    problems = []
    for name in sorted(shipped()):
        try:
            rows, _units = final_plan(name)
        except Exception as exc:  # a plan that does not replay is a failure, not a skip
            problems.append(f'{name}: final_plan raised {type(exc).__name__}: {exc}')
            continue
        for (leg, seq), row in sorted(rows.items()):
            kind = str(row['kind'])
            timeout = int(row['timeout_s'])
            if kind == 'open_proof' and timeout:
                problems.append(f'{name} leg {leg} seq {seq} (open_proof): timeout_s {timeout}, want 0')
            limit = limits['kPlanMaxHoldTimeoutS'] if kind == 'hold' else limits['kPlanMaxTimeoutS']
            if timeout > limit:
                problems.append(f'{name} leg {leg} seq {seq} ({kind}): timeout_s {timeout} over {limit}')
    return problems


DME_LIVE_FIX = '2026_12_06_00_tortoisebots_plan_dire_maul_east_live_fix.sql'
DME_CAMP_FIX = '2026_12_06_01_tortoisebots_plan_dire_maul_east_camp_fix.sql'
# The plan file the two migrations leave alone (the regeneration test compares it byte for byte).
DME_PLAN_SHA256 = '22ca7fcde856262a7e397f19fdcbd584758bd10362e353435f94413f6efe10c8'


DME_OPENING_STAND = (-176.0, -337.0)  # issue #931 round 5: the opening stand (both patrol lanes 26-29 yd off)
# The plan's own walk from -181.6 -334.9 to -166.4 -321.1 (the dme-4 run walked it). No point of it is both outside the
# stomper's aggro and in shot of both lanes, so the stand sits a few yd off it (no navmesh data in the repo).
DME_WALK_SEGMENT = ((-181.6, -334.933), (-166.4, -321.067))
DME_SHOT_YD = 33.0       # a ranged pull's shot (about 34 yd less kStandPullMarginYd 1, DungeonRunPolicy.h StandPullPackInShot)
DME_SHOT_MARGIN_YD = 4.0  # the own lane must come inside the shot with this margin
DME_AGGRO_YD = 22.0      # nothing else may stand or patrol closer than this to a stand
DME_SEEN_YD = 55.0       # a stand-pull row's centre is at most this far from its stand (the run reads a point within 60)
DME_IN_SHOT_UNIT_YD = 25.0  # no unit that is not pulled earlier within this of the own lane's in-shot points
# (row, guid) pairs exempt from the in-shot rule: the phase lasher 20300907 stands 17.3 yd from the turnaround (node 12) of
# the formation 803009430, 44.7 yd from the tank; it cannot be pulled earlier (its stand -110 -200 is on that turnaround).
DME_IN_SHOT_WAIVER = {((0, 25), 20300907)}


def seg_dist(p, a, b):
    """Distance from point p to the segment a-b (2 or 3 coordinates, all the same length)."""
    d = [bi - ai for ai, bi in zip(a, b)]
    length = sum(c * c for c in d)
    t = max(0.0, min(1.0, sum((pi - ai) * di for pi, ai, di in zip(p, a, d)) / length)) if length else 0.0
    return math.dist(p, [ai + t * di for ai, di in zip(a, d)])


def dme_round2_opening(steps, by_step, order, start_stand, dist):
    """The rebuilt opening of dire_maul_east (issue #931): one pack per fight from a new stand that the two patrol
    lanes pass in shot but outside aggro. The phase lasher and the whip lashers go first (every one of them stood
    22-25 yd from the stomper's in-shot loop node), then the stomper, then the tangler formation as a stand pull, then
    the static tangler camp 4290361 from its own stand on the walk (dme-8: the camp's old stand -172 -310 was 8.6 yd off
    the navmesh and the run stalled there twice; the walk lane at x -166.1 is the mesh, but there the formation's loop
    passes 18-21 yd off, so the camp is pulled once both loops are dead)."""
    errors = []
    after = order[order.index(start_stand) + 1:order.index(start_stand) + 12]
    kinds = [s['kind'] for s in after]
    want_kinds = ['move', 'pull', 'pull', 'pull', 'pull', 'move', 'pull', 'move', 'pull', 'move', 'pull']
    if kinds != want_kinds:
        return [f'the rows after the start stand are {kinds}, not stand, lasher, 3 whip lashers, stand, stomper, stand, '
                f'tangler group, camp stand, camp']
    stand1, lasher, lasher1, lasher2, lasher3, stand2, stomper, stand3, tangler, stand_camp, camp = after
    lashers = [lasher1, lasher2, lasher3]
    for st in (stand1, stand2, stand3):
        if abs(float(st['x']) - DME_OPENING_STAND[0]) > 0.01 or abs(float(st['y']) - DME_OPENING_STAND[1]) > 0.01:
            errors.append(f"the opening stand is at {st['x']} {st['y']}, not {DME_OPENING_STAND}")
        if str(st['comment']) != 'pull stand':
            errors.append('an opening stand row is not commented pull stand')
        # No navmesh/LOS data in the repo: the point stays within 6 yd of the plan's own walk.
        if seg_dist((float(st['x']), float(st['y'])), *DME_WALK_SEGMENT) > 6.0:
            errors.append('the opening stand is more than 6 yd from the plan walk -181.6 -334.9 to -166.4 -321.1')
    want = [(stomper, '11465', 8192, 60), (tangler, '11464,11462', 8192, None), (lasher, '13196', None, None),
            (camp, '11464,11462', None, None)]
    for row, entries, flags, param in want:
        if str(row['entries']) != entries:
            errors.append(f"opening pull {row['comment']} has entries {row['entries']}, not {entries}")
        if flags is not None and int(row['flags']) & flags == 0:
            errors.append(f'opening pull {entries} is not a stand pull (flag 8192)')
        if param is not None and int(row['param']) != param:
            errors.append(f'opening pull {entries} has param {row["param"]}, not {param} (clearance in yd)')
    if int(camp['flags']) != 0:
        errors.append('the static camp pull is not a plain pull')
    if [str(r['entries']) for r in lashers] != ['13022'] * 3 or [int(r['item']) for r in lashers] != [3, 2, 2]:
        errors.append('the whip lasher pulls are not 13022 in packs of 3/2/2')
    want_units = {int(stomper['seq']): [11465], int(tangler['seq']): [11462, 11462, 11464],
                  int(lasher['seq']): [13196], int(lashers[0]['seq']): [13022] * 3,
                  int(lashers[1]['seq']): [13022] * 2, int(lashers[2]['seq']): [13022] * 2,
                  int(camp['seq']): [11462, 11462, 11464]}
    for seq, entries in want_units.items():
        got = sorted(int(u['entry']) for u in by_step.get((0, seq), []))
        if got != entries:
            errors.append(f'opening step {seq} owns {got}, not {entries}')
    stand = stand1
    spawn = {11465: (-146.365, -347.14), 13196: (-146.427, -366.639)}
    for row, entry in ((stomper, 11465), (lasher, 13196)):
        near = math.dist((float(stand['x']), float(stand['y'])), spawn[entry])
        if near < 30.0:
            errors.append(f'the opening stand is {near:.1f} yd from the {entry} spawn')
    paths = {}
    for line in open(os.path.join(ROOT, 'data', 'plans', 'paths-map429.tsv'), encoding='utf-8'):
        if line.startswith('#'):
            continue
        pid, _node, x, y, _z = line.split()
        paths.setdefault(int(pid), []).append((float(x), float(y)))
    for pid in (803009440, 803009470):
        near = min(math.dist((float(stand['x']), float(stand['y'])), pt) for pt in paths[pid])
        # Out of aggro and in a ranged pull's shot (33 yd) of the lane with a 4 yd margin.
        if not 26.0 <= near <= DME_SHOT_YD - DME_SHOT_MARGIN_YD:
            errors.append(f'patrol {pid} passes {near:.1f} yd from the opening stand (want 26-29)')
    # The static camp 4290361 (+ treants 4290349/50, -159.1 -285.8) sits on the walk north and on both loops: it is pulled
    # after the stomper and the tangler formation (both loops dead) from a stand ON the walk lane x -166.133 (the navmesh
    # there: a server-filter path-check from the opening stand -176 -337 is complete to it; the old stand -172 -310 was
    # 8.6 yd off the mesh, dme-8 stalled on it twice), in shot of the camp and at least 30 yd from every pack still alive.
    cx, cy = float(camp['x']), float(camp['y'])
    if math.dist((cx, cy), (-159.1, -285.8)) > 0.2:
        errors.append(f"the camp pull is at {cx} {cy}, not at the camp -159.1 -285.8")
    sx, sy = float(stand_camp['x']), float(stand_camp['y'])
    if str(stand_camp['comment']) != 'pull stand':
        errors.append('the camp stand row is not commented pull stand')
    if seg_dist((sx, sy), (-166.133, -320.0), (-166.133, -303.733)) > 0.01:
        errors.append(f'the camp stand {sx} {sy} is not on the walk lane x -166.133 (y -320 to -303.7, the path-checked mesh)')
    if not int(stomper['seq']) < int(tangler['seq']) < int(camp['seq']):
        errors.append('the camp is not pulled after the stomper and the tangler formation (their loops pass 8-10 yd from it)')
    ckey = (0, int(camp['seq']))
    shot = math.dist((sx, sy), (cx, cy))
    if not 22.0 <= shot <= DME_SHOT_YD - 1.0:
        errors.append(f'the camp stand is {shot:.1f} yd from the camp (want 22-32: out of aggro, in shot)')
    for k, us in by_step.items():
        if k <= ckey or k[0] != 0:
            continue
        for u in us:
            d = math.dist((sx, sy), (float(u['x']), float(u['y'])))
            if d < 30.0:
                errors.append(f"the camp stand is {d:.1f} yd from unit {u['entry']} of step {k[1]} (want 30+)")
    for row in (stomper, tangler, camp):
        # Units of an earlier step are dead by then (the stomper's spawn is 7.5 yd from the tangler row's centre).
        others = [u for k, us in by_step.items() if k[0] == 0 and k[1] > int(row['seq']) for u in us
                  if int(u['entry']) in (11465, 11464, 11462) and k[1] < 35
                  and dist(row, u) <= float(row['radius'])]
        if others:
            errors.append(f"unit {others[0]['entry']} of another step stands inside the {row['entries']} row's radius")
    return errors


# TBF #953: the third live Zul'Farrak run (a test server, 2026-12-06) and the stairs migration.
ZF_STAIRS = os.path.join(ROOT, 'sql', 'world', '2026_12_06_02_tortoisebots_plan_zulfarrak_stairs_fix.sql')
ZF_MESH_POINTS = os.path.join(ROOT, 'data', 'zulfarrak-mesh-points.tsv')
ZF_MESH_MAX_YD = 5.0           # the run refuses a move whose path ends farther than this from its point (off-mesh)
ZF_AT_LEAST = 2097152          # ai::kPlanFlagDoneDataAtLeast
ZF_DONE_DATA = 8               # ai::kPlanFlagDoneData
ZF_STAIRS_ROWS = {(12, 11): 'move', (12, 17): 'hold', (13, 0): 'hold'}   # the only rows the stairs migration may write


def zf_apply_updates(rows, text):
    """The rows after a migration's UPDATE statements: thin wrapper over `apply_migration`."""
    return apply_migration(rows, (), text, 'zulfarrak')[0]


def zf_final_rows(skip=()):
    """(the plan file's rows, the rows after every zulfarrak migration on the tree, in filename order): the plan file, then each
    later migration's DELETEs, INSERTs and UPDATEs (the leg 9 fix, the trigger, the stairs fix, and whatever a later one adds, e.g. a
    leg 8 change); `skip` leaves migrations out (a file name, a path, or a fragment of the name)."""
    base_path, _mp = shipped()['zulfarrak']
    base = {(int(s['leg']), int(s['seq'])): dict(s) for s in read_plan(base_path)['ai_dungeon_step'][1]}
    rows, _ = final_plan('zulfarrak', skip=skip)
    return base, rows


def test_zulfarrak_stairs_fix():
    """TBF #953: the stairs move is on the mesh, every move point of the plan is within 5 yd of it (the offline probe's list),
    and the two event holds that wait for the pyramid phase end at the phase or later.

    The mesh itself (ForeverCore map 209's tiles) is not in the repository, so the check reads the probe's own output,
    forever/data/zulfarrak-mesh-points.tsv (nearest walkable point of every move row), and holds the plan to it: every move
    row of the final plan (after every zulfarrak migration on the tree) is listed at its point, and none is farther than
    5 yd."""
    problems = []
    if not os.path.exists(ZF_STAIRS):
        return [f'{os.path.basename(ZF_STAIRS)} is missing']
    text = open(ZF_STAIRS, encoding='utf-8').read()
    before, rows = zf_final_rows(skip=('crew_guard',))
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the stairs migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != set(ZF_STAIRS_ROWS):
        problems.append(f'the stairs migration writes rows {sorted(touched)}, not {sorted(ZF_STAIRS_ROWS)}')
    once = zf_apply_updates(rows, text)
    if zf_apply_updates(once, text) != once or any(
            {c: v for c, v in once[k].items() if c != 'comment'} != {c: v for c, v in rows[k].items() if c != 'comment'}
            for k in rows):
        problems.append('the stairs migration is not idempotent')
    # (1) the stairs move: moved up the ramp, still between its neighbours, listed on the mesh.
    old, new = zf_xyz(before[(12, 11)]), zf_xyz(rows[(12, 11)])
    if new == old:
        problems.append('leg 12 seq 11 still has the off-mesh point (1889.094 1244.127 28.903)')
    if abs(new[2] - 28.9) > 0.2 or math.dist(new[:2], old[:2]) > 6.0:
        problems.append(f'leg 12 seq 11 {new} moved off the stairs path (z 28.9, within 6 yd of {old})')
    for a, b in (((12, 10), (12, 11)), ((12, 11), (12, 12))):
        if math.dist(zf_xyz(rows[a]), zf_xyz(rows[b])) > ZF_LONG_HOP_YD:
            problems.append(f'leg {b[0]} seq {b[1]} is over {ZF_LONG_HOP_YD:.0f} yd from leg {a[0]} seq {a[1]}')
    # (2) every move point of the plan is on the mesh. The probe's list is matched by POINT (leg and seq are only where it
    # was probed): every move row of the plan, after every zulfarrak migration on the tree, must have its point listed within
    # 0.0015 yd, kind included, and none is farther than 5 yd. A listed point the plan does not use (a row another branch's
    # migration renumbers or drops) is not checked, so branches that move rows around merge in either order.
    probe = []
    if not os.path.exists(ZF_MESH_POINTS):
        problems.append('forever/data/zulfarrak-mesh-points.tsv is missing')
    else:
        for line in open(ZF_MESH_POINTS, encoding='utf-8'):
            if line.startswith('#') or not line.strip():
                continue
            leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
            probe.append((kind, (float(x), float(y), float(z)), float(off)))
    moves = {k: r for k, r in rows.items() if r['kind'] in ('move', 'move_direct')}
    missing = []
    for k, r in sorted(moves.items()):
        near = [e for e in probe if e[0] == r['kind'] and all(abs(a - b) <= 0.0015 for a, b in zip(e[1], zf_xyz(r)))]
        if not near:
            missing.append(k)
            continue
        off = max(e[2] for e in near)
        if off > ZF_MESH_MAX_YD:
            problems.append(f'leg {k[0]} seq {k[1]} {zf_xyz(r)} is {off:.2f} yd off the mesh (over {ZF_MESH_MAX_YD:.0f})')
    if missing:
        problems.append(f'move and pull rows of the plan whose point is not in the mesh list (probe them and add them): {missing[:8]}')
    stairs = [e for e in probe if all(abs(a - b) <= 0.0015 for a, b in zip(e[1], zf_xyz(rows[(12, 11)])))]
    if not stairs or max(e[2] for e in stairs) > 0.5:
        problems.append('leg 12 seq 11 is not on the stairs floor (over 0.5 yd off the mesh)')
    # (3) the pyramid phase holds: data 1 at 3 (wave 1) and 7 (wave 3) or more; the last phase (8) stays exact.
    for key, param in (((12, 17), '3'), ((13, 0), '7')):
        r = rows[key]
        if r['kind'] != 'hold' or str(r['entry']) != '1' or str(r['param']) != param:
            problems.append(f'leg {key[0]} seq {key[1]} is not the data 1 hold for {param}: {r["kind"]} {r["entry"]} {r["param"]}')
        if int(r['flags']) != ZF_DONE_DATA | ZF_AT_LEAST:
            problems.append(f'leg {key[0]} seq {key[1]} flags {r["flags"]}, not {ZF_DONE_DATA | ZF_AT_LEAST} (data, at least)')
    last = rows.get((15, 1))
    if last is None or int(last['flags']) != ZF_DONE_DATA or str(last['param']) != '8':
        problems.append('leg 15 seq 1 (the last phase, data 1 = 8) must stay an exact data hold')
    return problems


def test_zulfarrak_witch_doctor_one_owner():
    """TBF #1110: the Witch Doctor spawn 20081598 (entry 5650, 1631.850 1158.540 8.992) is owned by leg 8's pull group 1
    (seq 11) only, not also by leg 9 seq 2, and every move row of leg 8 has its own probe line in
    forever/data/zulfarrak-mesh-points.tsv (the mesh itself is not in the repository)."""
    problems = []
    rows, units = zf_final_plan()
    wx, wy, wz = 1631.850, 1158.540, 8.992
    owners = sorted({(int(u['leg']), int(u['seq'])) for u in units
                     if int(u['entry']) == 5650
                     and math.dist((float(u['x']), float(u['y']), float(u['z'])), (wx, wy, wz)) <= 0.05})
    if owners != [(8, 11)]:
        problems.append(f'the Witch Doctor spawn at {wx} {wy} is owned by {owners}, not only by leg 8 seq 11 (one pull owns it)')
    probe = set()
    if not os.path.exists(ZF_MESH_POINTS):
        problems.append('forever/data/zulfarrak-mesh-points.tsv is missing')
    else:
        for line in open(ZF_MESH_POINTS, encoding='utf-8'):
            if line.startswith('#') or not line.strip():
                continue
            leg, seq, kind = line.rstrip('\n').split('\t')[:3]
            if kind in ('move', 'move_direct'):
                probe.add((int(leg), int(seq)))
        missing = sorted(k for k, r in rows.items() if k[0] == 8 and r['kind'] in ('move', 'move_direct') and k not in probe)
        if missing:
            problems.append(f'leg 8 move rows with no line (same leg and seq) in zulfarrak-mesh-points.tsv: {missing}')
    return problems


def test_dire_maul_east_live_fix(name=DME_LIVE_FIX):
    """Issue #920's live-run fixes in the rows-only dire_maul_east migration (and, replayed, in issue #931's round 2).

    The plan file 2026_12_03_92 stays byte-identical to regenerate_high_plans.py, so the fix is a newer migration
    that replaces the step and unit rows only. It must pull the spawn-point group in parts from the start stand, give
    the treant/crusher and satyr packs a stand out of the next live pack's reach, and leave no move-to-move hop over
    60 yd (the loader's warning)."""
    path = os.path.join(ROOT, 'sql', 'world', name)
    if not os.path.exists(path):
        return [f'{name} is gone']
    T = read_plan(path)
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T.get('ai_dungeon_step_unit', (None, []))[1]
    errors = []
    round2 = name == DME_CAMP_FIX  # issue #931: the treants are pulled with the tangler, kill_first opens 11462
    if 'ai_dungeon_plan' in T:
        errors.append('the live-fix migration inserts a plan row (the plan test would treat it as the plan)')
    legs = sorted({l for (l, _q) in steps})
    if legs != [0, 1, 2, 3]:
        errors.append(f'legs are {legs}')
    for leg in legs:
        seqs = sorted(q for (l, q) in steps if l == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} steps are not 0..{len(seqs) - 1}')
    if not steps or min(steps) != (0, 0):
        errors.append('the first step is not leg 0 seq 0')
    counts = header_counts(path, 'dire_maul_east')
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    want = (len(legs), len(steps), pulls, len(units))
    if counts != want:
        errors.append(f'header counts {counts}, rows {want}')

    def dist(a, b):
        return math.dist((float(a['x']), float(a['y']), float(a['z'])),
                         (float(b['x']), float(b['y']), float(b['z'])))

    # Decision 4: every move-to-move hop at most 60 yd.
    prev = None
    for s in (steps[k] for k in sorted(steps)):
        if s['kind'] in ('move', 'move_direct', 'move_hop_exact'):
            if prev is not None and dist(prev, s) > 60.0:
                errors.append(f"move leg {s['leg']} seq {s['seq']} is {dist(prev, s):.1f} yd from the move before it")
            prev = s

    by_step = {}
    for u in units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    if any(s['kind'] == 'pull' and not by_step.get((int(s['leg']), int(s['seq']))) for s in steps.values()):
        errors.append('a pull step has no unit row')

    spawns, _ = P.read_spawns(429)
    spawn_keys = {(int(sp['entry']), round(float(sp['x']), 3), round(float(sp['y']), 3), round(float(sp['z']), 3))
                  for sp in spawns}
    by_entry = {}
    for sp in spawns:
        by_entry.setdefault(int(sp['entry']), []).append(sp)
    seen = {}
    for u in units:
        key = (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3))
        if key not in spawn_keys:
            # A patrol row may sit on a waypoint: the plan test matches it to a spawn of its entry within 25 yd.
            near = min((math.dist((float(u['x']), float(u['y']), float(u['z'])),
                                  (float(sp['x']), float(sp['y']), float(sp['z'])))
                        for sp in by_entry.get(int(u['entry']), [])), default=float('inf'))
            if u['role'] != 'patrol' or near > P.PATROL_YD:
                errors.append(f"unit {u['entry']} at {key[1:]} is not a spawn")
        if key in seen and seen[key] != (int(u['leg']), int(u['seq'])):
            errors.append(f"unit {u['entry']} at {key[1:]} is owned by two steps")
        seen[key] = (int(u['leg']), int(u['seq']))

    # Decision 1: the opening group is pulled in parts from the start stand.
    stand = next((s for s in steps.values() if s['kind'] == 'move' and abs(float(s['x']) + 188.8) < 0.01
                  and abs(float(s['y']) + 336.267) < 0.01), None)
    if stand is None:
        return errors + ['the opening stand move at -188.8 -336.3 is gone']
    order = [steps[(0, q)] for q in range(1 + max(q for (l, q) in steps if l == 0))]
    if round2:
        errors += dme_round2_opening(steps, by_step, order, stand, dist)
        opening = []
    else:
        opening = order[order.index(stand) + 1:order.index(stand) + 7]
    if round2:
        pass
    elif [s['kind'] for s in opening] != ['pull'] * 6:
        errors.append(f'the six rows after the opening stand are {[s["kind"] for s in opening]}')
    else:
        want_entries = ['11464', '13196', '11465', '13022', '13022', '13022']
        got_entries = [str(s['entries']) for s in opening]
        if got_entries != want_entries:
            errors.append(f'opening pull entries are {got_entries}, not {want_entries}')
        if any(int(s['flags']) & 8192 == 0 for s in opening):
            errors.append('an opening pull is not a stand pull (flag 8192)')
        lashers = [s for s in opening if str(s['entries']) == '13022']
        if [int(s['item']) for s in lashers] != [3, 2, 2]:
            errors.append(f"the whip lasher pulls carry {[int(s['item']) for s in lashers]}, not 3/2/2")
        opening_units = [u for s in opening for u in by_step.get((0, int(s['seq'])), [])]
        want_keys = [11464, 11465] + [13022] * 7 + [13196]
        if sorted(int(u['entry']) for u in opening_units) != sorted(want_keys):
            errors.append(f'the opening pulls own {sorted(int(u["entry"]) for u in opening_units)}')
        near = min(dist(stand, u) for u in opening_units)
        if near < 40.0:
            errors.append(f'the opening stand is {near:.1f} yd from an opening unit (the party stands in the group)')
        paths = {}
        for line in open(os.path.join(ROOT, 'data', 'plans', 'paths-map429.tsv'), encoding='utf-8'):
            if line.startswith('#'):
                continue
            pid, _node, x, y, z = line.split()
            paths.setdefault(int(pid), []).append((float(x), float(y), float(z)))
        for pid in (803009440, 803009470):
            near = min(math.dist((float(stand['x']), float(stand['y']), float(stand['z'])), pt) for pt in paths[pid])
            if near < 35.0:
                errors.append(f'patrol {pid} comes within {near:.1f} yd of the opening stand')
    if any(int(s['leg']) == 0 and s['kind'] == 'pull'
           and str(s['comment']) in ('pull group 10', 'pull group 11', 'pull group 12') for s in steps.values()):
        errors.append('an old opening pull row (leg 0 groups 10-12) is still in the plan')
    g8 = next((s for s in steps.values() if int(s['leg']) == 0 and s['kind'] == 'pull'
               and str(s['comment']) == 'pull group 8'), None)
    if round2:
        if g8 is not None:
            errors.append('pull group 8 (the treants) is still a separate pull: they are pulled with the tangler')
    elif g8 is None or str(g8['entries']) != '11462':
        errors.append(f"pull group 8 is {None if g8 is None else g8['entries']}, not the treants only")

    # Decisions 2 and 3: one stand per pack, out of the next live pack's reach.
    for group in ((9, 14, 15, 25) if round2 else (8, 9, 14, 15, 25)):
        pull = next((s for s in steps.values() if int(s['leg']) == 0 and s['kind'] == 'pull'
                     and str(s['comment']) == f'pull group {group}'), None)
        if pull is None:
            errors.append(f'pull group {group} is gone')
            continue
        key = (int(pull['leg']), int(pull['seq']))
        prev = steps.get((key[0], key[1] - 1))
        if prev is None or prev['kind'] != 'move' or str(prev['comment']) != 'pull stand':
            errors.append(f'pull group {group} has no stand move right before it')
            continue
        own = min((dist(prev, u) for u in by_step.get(key, [])), default=float('inf'))
        if own > 45.0:
            errors.append(f'the pull group {group} stand is {own:.1f} yd from its own pack')
        later = [u for (l, q), us in by_step.items() if (l, q) > key for u in us]
        other = min((dist(prev, u) for u in later), default=float('inf'))
        if other <= 30.0:
            errors.append(f'the pull group {group} stand is {other:.1f} yd from the next live pack')
        reach = max(float(pull['radius']), 10.0)
        if min((dist(pull, u) for u in later), default=float('inf')) <= reach:
            errors.append(f'pull group {group} reaches the next live pack')
        if group == 25 and len(by_step.get(key, [])) > 3:
            errors.append('the satyr group is larger than three and not split')

    # The rows-only migration is idempotent and puts the tangler first in kill_first.
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_plan (plan TEXT, kill_first TEXT);'
                         'CREATE TABLE ai_dungeon_step (plan TEXT, leg INTEGER, seq INTEGER, kind TEXT, entry INTEGER,'
                         ' x REAL, y REAL, z REAL, radius REAL, item INTEGER, param INTEGER, flags INTEGER,'
                         ' timeout_s INTEGER, entries TEXT, comment TEXT, door INTEGER);'
                         'CREATE TABLE ai_dungeon_step_unit (plan TEXT, leg INTEGER, seq INTEGER, idx INTEGER,'
                         ' entry INTEGER, x REAL, y REAL, z REAL, role TEXT, comment TEXT);'
                         "INSERT INTO ai_dungeon_plan VALUES ('dire_maul_east', '11461,13196,11457');")
        sql = open(path, encoding='utf-8').read().replace('START TRANSACTION;', 'BEGIN;')
        for _ in range(2):
            db.executescript(sql)
            got = (db.execute('SELECT COUNT(*) FROM ai_dungeon_step').fetchone()[0],
                   db.execute('SELECT COUNT(*) FROM ai_dungeon_step_unit').fetchone()[0])
            if got != (len(steps), len(units)):
                errors.append(f'the migration is not idempotent (second run leaves {got})')
                break
        want_kill = '11462,11464,13196,11461,11457' if round2 else '11464,13196,11461,11457'
        if db.execute('SELECT kill_first FROM ai_dungeon_plan').fetchone()[0] != want_kill:
            errors.append(f'the migration does not set kill_first to {want_kill}')
    return errors


def dme_named_guids_exist(path, T, spawns, paths):
    """Every spawn a dire_maul_east row names (a map 429 guid, `429xxxx`, in a step row's comment; `patrol N` is a waypoint path)
    is a spawn of spawns-map429.tsv, its entry is one the row pulls, and a unit row of that row stands on it (within
    0.01 yd). Each `patrol N` is a path of the file. dme-8 (12-08): the run note asked for guids 4290355-4290358 and
    4290360, which exist on no server; the rows name 4290349/50/59/61, which exist (live-only, read from the world DB)."""
    errors = []
    name = os.path.basename(path)
    by_guid = {s['guid']: s for s in spawns}
    units = T['ai_dungeon_step_unit'][1]
    for s in T['ai_dungeon_step'][1]:
        key = (int(s['leg']), int(s['seq']))
        for m in re.finditer(r'(\bpatrol )?\b(429\d{4}|(?<=patrol )\d{7,9})\b', str(s['comment'])):
            num = int(m.group(2))
            if m.group(1):
                if num not in paths:
                    errors.append(f'{name} {key}: patrol {num} is no waypoint path of spawns-map429.tsv')
                continue
            sp = by_guid.get(num)
            if sp is None:
                errors.append(f'{name} {key}: guid {num} named in the row is not a spawn of spawns-map429.tsv')
                continue
            entries = {int(e) for e in str(s['entries']).split(',') if e}
            if int(s['entry']):
                entries.add(int(s['entry']))
            if sp['entry'] not in entries:
                errors.append(f'{name} {key}: guid {num} is a {sp["entry"]}, not an entry the row pulls')
            if not any((int(u['leg']), int(u['seq'])) == key and int(u['entry']) == sp['entry'] and
                       math.dist((float(u['x']), float(u['y']), float(u['z'])), (sp['x'], sp['y'], sp['z'])) <= 0.01
                       for u in units):
                errors.append(f'{name} {key}: guid {num} ({sp["entry"]}) has no unit row of the row on its spawn')
    return errors


def dme_stand_pull_distances(steps, by_step, units, spawns, paths):
    """Every stand-pull row (flag 8192) of dire_maul_east: its stand (the move row right before it) is at least 22 yd from
    every spawn and every patrol lane that is still alive then (not owned by an earlier or the same step) and not the
    row's own, and the row's own patrol lane comes within 33 - 4 yd of it (in the ranged shot with a margin). A lane is
    measured to its segments for the 22 yd floor and to its nodes for the 29 yd ceiling, so the check is the harder one."""
    errors = []

    def owner(spawn):
        best = None
        for u in units:
            if int(u['entry']) != spawn['entry']:
                continue
            d = math.dist((float(u['x']), float(u['y']), float(u['z'])), (spawn['x'], spawn['y'], spawn['z']))
            if d <= 15.0 and (best is None or d < best[0]):
                best = (d, (int(u['leg']), int(u['seq'])))
        return None if best is None else best[1]

    owners = {s['guid']: owner(s) for s in spawns}

    def lane_nodes(pid):
        return list(paths[pid])

    for key, row in sorted(steps.items()):
        if row['kind'] != 'pull' or int(row['flags']) & 8192 == 0:
            continue
        stand = steps.get((key[0], key[1] - 1))
        if stand is None or stand['kind'] != 'move':
            errors.append(f'stand pull {key} has no stand row before it')
            continue
        at = (float(stand['x']), float(stand['y']), float(stand['z']))
        own_lanes = {s['path'] for s in spawns if s['path'] and owners[s['guid']] == key}
        for s in spawns:
            if owners[s['guid']] is not None and owners[s['guid']] <= key:
                continue  # pulled by this or an earlier row: dead by the time the next stand is taken
            d = math.dist(at, (s['x'], s['y'], s['z']))
            if owners[s['guid']] != key and d < DME_AGGRO_YD:
                errors.append(f"stand {key}: {s['entry']} (guid {s['guid']}) spawns {d:.1f} yd from the stand (min 22)")
            if s['path'] and s['path'] not in own_lanes and s['path'] in paths:
                nodes = lane_nodes(s['path'])
                near = min(seg_dist(at, nodes[i], nodes[(i + 1) % len(nodes)]) for i in range(len(nodes)))
                if near < DME_AGGRO_YD:
                    errors.append(f"stand {key}: lane {s['path']} of {s['entry']} passes {near:.1f} yd from the stand (min 22)")
        # The run only reads a row's point within kSeeYd (60 yd) of the lead bot (TbRunFactsPure.h f.seen): at the stand the
        # point must be well inside it, else the row walks off its stand 'approaching the pack' (dme-7 steps 5 and 22).
        to_centre = math.dist(at[:2], (float(row['x']), float(row['y'])))
        if to_centre > DME_SEEN_YD:
            errors.append(f"stand {key}: the row's centre is {to_centre:.1f} yd from the stand (want <= {DME_SEEN_YD:.0f}: the run sees 60)")
        if not own_lanes:
            continue  # a stand pull of a static pack: nothing to check against a lane
        # Where the own lane is in the tank's shot, no unit that is not pulled earlier may stand within 25 yd of it.
        for pid in own_lanes:
            nodes = lane_nodes(pid)
            shot_pts = []
            for i in range(len(nodes)):
                a, b = nodes[i], nodes[(i + 1) % len(nodes)]
                n = max(1, int(math.dist(a, b)))
                shot_pts += [tuple(a[j] + (b[j] - a[j]) * t / n for j in range(3)) for t in range(n + 1)]
            shot_pts = [pt for pt in shot_pts if math.dist(at[:2], pt[:2]) <= DME_SHOT_YD - DME_SHOT_MARGIN_YD]
            for s in spawns:
                if owners[s['guid']] is not None and owners[s['guid']] <= key:
                    continue
                if (key, s['guid']) in DME_IN_SHOT_WAIVER:
                    continue
                d = min((math.dist(pt, (s['x'], s['y'], s['z'])) for pt in shot_pts), default=float('inf'))
                if d < DME_IN_SHOT_UNIT_YD:
                    errors.append(f"stand {key}: {s['entry']} (guid {s['guid']}) stands {d:.1f} yd from where lane {pid} is "
                                  f"in shot of the stand and is not pulled earlier (min {DME_IN_SHOT_UNIT_YD:.0f})")
        for pid in own_lanes:
            near = min(math.dist(at, n) for n in lane_nodes(pid))
            if near > DME_SHOT_YD - DME_SHOT_MARGIN_YD:
                errors.append(f"stand {key}: its own lane {pid} comes within {near:.1f} yd of the stand (want <= 29)")
    return errors


def test_dire_maul_east_camp_fix():
    """Issue #931 (round 2 of the Dire Maul East live run): the tangler opening, the strip at y -200 and the satyr camps.

    The opening (steps 2-9) pulls one pack per fight from a new stand at -176 -337: stomper 11465 (stand pull, param
    60), then the tangler 11464 + treants 11462 (stand pull; the treants have no pull of their own), the phase lasher
    13196 and the whip lashers 3/2/2. On the strip at y -200 the whip lashers, stomper 11465, the tangler + treants pack
    (group 3, a stand pull from -132 -201: its patrol walks to its turnaround 27 yd off), phase lasher 13196 and crusher 13021 are
    each pulled alone, west to east; all but group 3 from a stand 19-25 yd off.
    The leg-0 camp 11454/11455/11456 (pull group 49) is one social group, pulled from a stand 19-25 yd off. In leg 1
    the three camps on the walk west (pull groups 26, 27, 28, and 29's 13197 next to them) are each pulled once, east
    to west, before the walk reaches them, group 26 and 28 from a stand 19-25 yd east of their nearest unit."""
    import hashlib
    path = os.path.join(ROOT, 'sql', 'world', DME_CAMP_FIX)
    if not os.path.exists(path):
        return [f'{DME_CAMP_FIX} is gone']
    errors = []
    plan92 = os.path.join(ROOT, 'sql', 'world', '2026_12_03_92_tortoisebots_plan_dire_maul_east.sql')
    if hashlib.sha256(open(plan92, 'rb').read()).hexdigest() != DME_PLAN_SHA256:
        errors.append('2026_12_03_92 (the plan file) is changed: the fixes belong in the rows-only migrations')
    errors += test_dire_maul_east_live_fix(DME_CAMP_FIX)
    T = read_plan(path)
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T['ai_dungeon_step_unit'][1]
    by_step = {}
    for u in units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def named(leg, comment):
        # `pull group 3` is the stand pull `pull group 3; stand pull ...`: its comment only starts with the name.
        found = [k for k, s in steps.items() if k[0] == leg and s['kind'] == 'pull'
                 and (str(s['comment']) == comment or str(s['comment']).startswith(comment + ';'))]
        if len(found) != 1:
            errors.append(f'leg {leg} {comment}: {len(found)} rows, not one')
            return None
        return found[0]

    spawns, paths_429 = P.read_spawns(429)
    # 1. The opening tangler row: the tangler and both treants in one stand pull; the treants have no pull of their own.
    step2 = next((s for k, s in steps.items() if k[0] == 0 and str(s['entries']) == '11464,11462'
                  and str(s['comment']).startswith('opening: tangler')), None)
    key2 = None if step2 is None else (0, int(step2['seq']))
    if step2 is None or float(step2['radius']) < 5.0 or int(step2['flags']) & 8192 == 0:
        errors.append('the opening tangler + treants row is gone, has no radius or is not a stand pull')
    else:
        own2 = by_step.get(key2, [])
        if sorted(int(u['entry']) for u in own2) != [11462, 11462, 11464]:
            errors.append('the opening tangler row does not own the tangler 11464 and the two treants 11462')
        # A stand-pull row's centre sits on its own formation's loop (the run only reads a point within 60 yd of the lead
        # bot, and the formation's spawn is 80 yd from the stand); its unit rows stay on the spawns.
        lane_pt = min(math.dist(pos(step2)[:2], pt[:2]) for pt in paths_429[803009440])
        if lane_pt > 0.5:
            errors.append(f'the opening tangler row centre is {lane_pt:.1f} yd from a node of its loop 803009440')
        if not any(int(u['entry']) == 11464 and u['role'] == 'pack' and math.dist(pos(u)[:2], (-143.531, -263.738)) < 0.1
                   for u in own2):
            errors.append('the opening tangler row does not keep the unit rows on the formation spawns')
        for other, us in by_step.items():
            for u in us:
                if other != key2 and other[0] == 0 and int(u['entry']) in (11462, 11464) \
                        and math.dist(pos(step2), pos(u)) <= float(step2['radius']):
                    errors.append(f"unit {u['entry']} of step {other} stands inside the opening radius")
    if sum(1 for s in steps.values() if str(s['entries']) == '11464,11462' and int(s['leg']) == 0
           and float(s['y']) < -150 and float(s['x']) < 0) != 3:
        errors.append('leg 0 does not have exactly three tangler + treants pull rows west of x 0 (opening camp, opening '
                      'formation, group 3)')
    if any(str(s['entries']) == '11462' for s in steps.values()):
        errors.append('a separate treant 11462 pull row is left in the plan')
    if any(int(u['entry']) == 11462 and (int(u['leg']), int(u['seq'])) != key2 and int(u['leg']) == 0
           and math.dist(pos(u), (-143.0, -261.0, -4.1)) < 10 for u in units):
        errors.append('a treant at the opening spawn is owned by a second step')

    # 2. The new pull rows: their units inside the radius, no other row's unit inside it, stands 19-25 yd off.
    camps = {(0, 'pull group 44'): True, (0, 'pull group 49'): True, (1, 'pull group 29'): False,
             (1, 'pull group 28'): True, (1, 'pull group 27'): False, (1, 'pull group 26'): True}
    keys = {}
    for (leg, comment), staged in camps.items():
        key = named(leg, comment)
        if key is None:
            continue
        keys[(leg, comment)] = key
        pull = steps[key]
        own = by_step.get(key, [])
        if not own:
            errors.append(f'leg {leg} {comment} has no unit rows')
        for u in own:
            if math.dist(pos(pull), pos(u)) > float(pull['radius']):
                errors.append(f'leg {leg} {comment}: unit {u["entry"]} is outside the pull radius')
        for other, us in by_step.items():
            if other == key:
                continue
            for u in us:
                if math.dist(pos(pull), pos(u)) <= float(pull['radius']):
                    errors.append(f'leg {leg} {comment}: unit {u["entry"]} of step {other} stands inside its radius')
        if staged:
            stand = steps.get((key[0], key[1] - 1))
            if stand is None or stand['kind'] != 'move' or str(stand['comment']) != 'pull stand':
                errors.append(f'leg {leg} {comment} has no pull stand right before it')
                continue
            nearest = min((math.dist(pos(stand), pos(u)) for u in own), default=0.0)
            if not 19.0 <= nearest <= 25.0:
                errors.append(f'leg {leg} {comment}: the stand is {nearest:.1f} yd from its nearest unit (want 19-25)')
            later = [u for k, us in by_step.items() if k > key for u in us]
            other = min((math.dist(pos(stand), pos(u)) for u in later), default=float('inf'))
            if other <= 30.0:
                errors.append(f'leg {leg} {comment}: the stand is {other:.1f} yd from the next live pack')
    # 2b. The strip at y -200: each pack pulled alone, west to east. The stand packs (whip lashers, stomper, phase lasher,
    # crusher) are pulled from a stand 19-25 yd off and 30+ yd off any later pack. The tangler + treants pack (group 3) is
    # a patrol that walks to its turnaround 27 yd from its stand at -132 -201: a stand pull (8192), after the stomper and BEFORE the phase lasher.
    strip = [named(0, f'pull group {g}') for g in (1, 7, 3, 2, 6)]
    if None not in strip:
        if strip != sorted(strip) or strip[-1][1] - strip[0][1] > 12:
            errors.append('leg 0: the strip packs (groups 1, 7, 3, 2, 6) are not pulled west to east in one block')
        for key in strip:
            stand = steps.get((key[0], key[1] - 1))
            if stand is None or stand['kind'] != 'move' or str(stand['comment']) != 'pull stand':
                errors.append(f'leg 0 {steps[key]["comment"]} has no pull stand right before it')
                continue
            own = by_step.get(key, [])
            if key == strip[2]:
                if abs(float(stand['x']) + 132.0) > 0.01 or abs(float(stand['y']) + 201.0) > 0.01:
                    errors.append('leg 0 pull group 3 is not pulled from the stand at -132 -201')
                if int(steps[key]['flags']) & 8192 == 0:
                    errors.append('leg 0 pull group 3 is not a stand pull (flag 8192)')
                if str(steps[key]['entries']) != '11464,11462' or sorted(int(u['entry']) for u in own) != [11462, 11462, 11464]:
                    errors.append('leg 0 pull group 3 is not the tangler 11464 + two treants 11462')
                continue
            nearest = min(math.dist(pos(stand), pos(u)) for u in own)
            if not 19.0 <= nearest <= 25.0:
                errors.append(f'leg 0 {steps[key]["comment"]}: the stand is {nearest:.1f} yd from its nearest unit (want 19-25)')
            later = [u for k, us in by_step.items() if k > key for u in us]
            other = min(math.dist(pos(stand), pos(u)) for u in later)
            if other <= 30.0:
                errors.append(f'leg 0 {steps[key]["comment"]}: the stand is {other:.1f} yd from the next live pack')
            elites = [u for u in own if int(u['entry']) != 13022]
            if len(elites) > 2:
                errors.append(f'leg 0 {steps[key]["comment"]} takes {len(elites)} elites; at most 2 per strip pull')
        lone = {k: sorted(int(u['entry']) for u in by_step[k]) for k in strip}
        if lone[strip[1]] != [11465] or lone[strip[3]] != [13196] or lone[strip[4]] != [13021]:
            errors.append('leg 0: stomper, phase lasher and crusher are not three separate single-unit pulls')
        if [k for k, s in steps.items() if k[0] == 0 and abs(float(s['x']) + 75.0) < 0.01 and abs(float(s['y']) + 195.0) < 0.01]:
            errors.append('leg 0: the walk-in point -75 -195 (18 yd from the treants) is still a route point')
    errors += dme_stand_pull_distances(steps, by_step, units, spawns, paths_429)
    errors += dme_named_guids_exist(path, T, spawns, paths_429)
    if len(T['ai_dungeon_step'][1]) != 366:
        errors.append(f'{DME_CAMP_FIX} has {len(T["ai_dungeon_step"][1])} step rows, want 366')
    if len(units) != 282:
        errors.append(f'{DME_CAMP_FIX} has {len(units)} unit rows, want 282')
    camp44 = keys.get((0, 'pull group 44'))
    if camp44 is not None and sorted(int(u['entry']) for u in by_step[camp44]) != [11452, 11452, 11453]:
        errors.append('pull group 44 is not 11452 x2 + 11453')
    camp0 = keys.get((0, 'pull group 49'))
    if camp0 is not None:
        want = sorted([11454, 11455, 11456])
        if sorted(int(u['entry']) for u in by_step[camp0]) != want:
            errors.append('pull group 49 is not 11454/11455/11456')
        if len(by_step[camp0]) > 3:
            errors.append('pull group 49 grew past the one social group of three')

    # 3. Leg 1: each camp pulled once, east to west, before the walk turns north (-137.9 -380.5).
    turn = next((k for k, s in steps.items() if k[0] == 1 and s['kind'] == 'move'
                 and abs(float(s['x']) + 137.867) < 0.01 and abs(float(s['y']) + 380.533) < 0.01), None)
    if turn is None:
        errors.append('leg 1: the walk-west turn point is gone')
    chain = [keys.get((1, c)) for c in ('pull group 29', 'pull group 28', 'pull group 27', 'pull group 26')]
    if None not in chain:
        if chain != sorted(chain):
            errors.append('leg 1: the camps are not pulled east to west (groups 29, 28, 27, 26)')
        if turn is not None and chain[-1] > turn:
            errors.append('leg 1: a camp is still pulled after the walk west passed it')
        tail = [s for k, s in steps.items() if k[0] == 1 and k > chain[-1] and s['kind'] == 'pull'
                and str(s['entries']) in ('11452,11453', '11452,11453,13276,11457', '11456')
                and abs(float(s['y']) + 395) < 15 and float(s['x']) > -100 and float(s['x']) < 5]
        if tail:
            errors.append('leg 1: a camp pull row is left in the tail of the leg (one pull per camp)')
    return errors


# TBF #970: the deep-water flag (524288) on dev's Blackfathom Deeps plan.
BFD_SWIM_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_07_00_tortoisebots_plan_blackfathom_deeps_swim_rows.sql')
BFD_SWIM_FLAG = 524288
# The entrance pool and the Ghamoo-ra basin, from the forever-agent export's flagged rows (v16 map probe, 2026-12-05):
# (leg, seq, kind) of the plan rows that stand on the pool crossing. The entry walk's rows before seq 15 are dry.
BFD_POOL_CROSSING = [(0, 15, 'move'), (0, 16, 'pull'), (0, 17, 'move'), (0, 18, 'move'), (0, 19, 'pull'), (0, 20, 'move'),
                     (0, 21, 'move'), (0, 32, 'move'), (0, 33, 'move'), (0, 34, 'pull')]
BFD_DRY_ENTRY = list(range(0, 15))
# Every row the migration flags, as (leg, seq, kind, x, y, z) read from the export's wet rows (nearest rule in the migration header):
# the test fails on a missing or an extra flagged row, whatever the header says.
BFD_SWIM_ROWS = [
    (0, 15, 'move', -276.8, 66.93, -57.91),
    (0, 16, 'pull', -302.44, 70.65, -63.5),
    (0, 17, 'move', -296.94, 66.4, -57.91),
    (0, 18, 'move', -317.07, 65.87, -57.91),
    (0, 19, 'pull', -334.29, 78.18, -60.67),
    (0, 20, 'move', -328.53, 82.4, -57.91),
    (0, 21, 'move', -335.58, 86.19, -57.91),
    (0, 29, 'move', -370.4, 180.0, -55.78),
    (0, 30, 'move', -350.4, 194.93, -55.78),
    (0, 31, 'move', -320.0, 192.0, -55.78),
    (0, 32, 'move', -323.85, 193.84, -55.78),
    (0, 33, 'move', -323.85, 193.84, -64.68),
    (0, 34, 'pull', -326.35, 191.84, -65.6),
    (0, 38, 'pull', -361.31, 200.09, -65.44),
    (0, 39, 'pull', -365.81, 221.56, -67.72),
    (0, 41, 'pull', -374.64, 237.53, -67.06),
    (0, 49, 'move', -447.53, 260.64, -57.36),
    (0, 50, 'pull', -462.53, 279.64, -62.82),
    (0, 51, 'pull', -480.21, 274.26, -65.29),
    (0, 52, 'pull', -505.23, 249.24, -64.08),
    (0, 53, 'pull', -516.05, 223.75, -62.81),
    (0, 54, 'pull', -534.88, 220.77, -62.74),
    (0, 55, 'pull', -550.86, 225.47, -61.45),
    (0, 56, 'pull', -567.35, 221.68, -57.47),
    (0, 57, 'pull', -568.34, 238.63, -57.4),
    (0, 68, 'pull', -515.22, 189.16, -65.34),
    (0, 70, 'pull', -495.37, 213.27, -59.64),
    (0, 78, 'pull', -389.2, 178.55, -56.87),
    (2, 6, 'pull', -302.44, 70.65, -63.5),
    (2, 7, 'pull', -334.29, 78.18, -60.67),
    (2, 93, 'pull', -277.16, 43.62, -66.96),
    (2, 137, 'move', -500.0, -74.4, -43.698),
    (2, 140, 'move', -495.467, -80.0, -43.698),
    (2, 141, 'move', -500.0, -74.4, -43.698),
    (4, 0, 'move', -726.514, -118.253, -36.898),
    (4, 1, 'pull', -726.51, -118.25, -36.9),
    (4, 8, 'pull', -753.07, -87.34, -40.87),
    (4, 14, 'pull', -721.46, -80.0, -37.7),
    (4, 15, 'pull', -700.74, -77.35, -38.34),
    (4, 35, 'boss', -746.744, -169.427, -50.624),
]


def bfd_swim_rows():
    """{(leg, seq): row} of dev's blackfathom_deeps steps after the swim migration's UPDATEs (flags OR-ed in), and the
    UPDATE keys the migration names, as (leg, seq, kind, x, y)."""
    base = os.path.join(ROOT, 'sql', 'world', '2026_12_04_00_tortoisebots_plan_blackfathom_deeps.sql')
    rows = {(int(s['leg']), int(s['seq'])): dict(s) for s in read_plan(base)['ai_dungeon_step'][1]}
    keys = []
    if os.path.exists(BFD_SWIM_FIX):
        text = open(BFD_SWIM_FIX, encoding='utf-8').read()
        for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `flags` = `flags` \| (\d+) WHERE `plan` = 'blackfathom_deeps' AND "
                             r"`leg` = (\d+) AND `seq` = (\d+) AND `kind` = '(\w+)' AND ABS\(`x` - \(([-\d.]+)\)\) < 0.01 "
                             r"AND ABS\(`y` - \(([-\d.]+)\)\) < 0.01;", text):
            flag, leg, seq, kind, x, y = int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4), float(m.group(5)), float(m.group(6))
            keys.append((leg, seq, kind, x, y))
            row = rows.get((leg, seq))
            if row and row['kind'] == kind and abs(float(row['x']) - x) < 0.01 and abs(float(row['y']) - y) < 0.01:
                row['flags'] = int(row['flags']) | flag
    return rows, keys


def test_blackfathom_swim_rows():
    """TBF #970: dev's Blackfathom Deeps plan carries the deep-water flag on the pool crossings.

    The 12-04 plan had no row with the flag, so the swim walks never met flagged data. The swim migration flags the rows the
    forever-agent export's wet rows cover and changes nothing else: every UPDATE names a real row of the plan (leg, seq, kind,
    point), only move, pull and boss rows are flagged, the entrance pool and the Ghamoo-ra pool crossings are flagged, the dry
    entry walk before the pool is not, and the file adds no plan row (the plan test would treat it as the plan)."""
    problems = []
    if not os.path.exists(BFD_SWIM_FIX):
        return [f'{os.path.basename(BFD_SWIM_FIX)} is missing: dev\'s Blackfathom plan has no wet rows']
    text = open(BFD_SWIM_FIX, encoding='utf-8').read()
    if re.search(r'\b(INSERT|DELETE)\b', text):
        problems.append('the swim migration inserts or deletes rows (it only sets the flag)')
    if len(re.findall(r'UPDATE `', text)) != len(re.findall(r"UPDATE `ai_dungeon_step` SET `flags` = `flags` \| 524288 WHERE `plan` = 'blackfathom_deeps'", text)):
        problems.append('an UPDATE of the swim migration is not the flag OR on a blackfathom_deeps step')
    rows, keys = bfd_swim_rows()
    flagged = {k: r for k, r in rows.items() if int(r['flags']) & BFD_SWIM_FLAG}
    if len(keys) != len(set(keys)):
        problems.append('the swim migration flags a row twice')
    if len(flagged) != len(keys):
        problems.append(f'{len(keys)} UPDATEs but {len(flagged)} flagged rows: an UPDATE names no row of the plan')
    for leg, seq, kind, x, y in keys:
        row = rows.get((leg, seq))
        if row is None or row['kind'] != kind or abs(float(row['x']) - x) > 0.01 or abs(float(row['y']) - y) > 0.01:
            problems.append(f'UPDATE leg {leg} seq {seq} {kind} ({x} {y}) matches no row of the plan')
        elif kind not in ('move', 'pull', 'boss'):
            problems.append(f'leg {leg} seq {seq}: the flag is only valid on a move, pull or boss row, not {kind}')
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) swim rows', text)
    legs = {int(r['leg']) for r in rows.values()}
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    if not counts:
        problems.append('the swim migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N swim rows` header')
    elif tuple(int(g) for g in counts.groups()) != (len(legs), len(rows), pulls,
                                                    len(read_plan(os.path.join(ROOT, 'sql', 'world', '2026_12_04_00_tortoisebots_plan_blackfathom_deeps.sql')).get('ai_dungeon_step_unit', (None, []))[1]),
                                                    len(keys)):
        problems.append(f'the swim migration header counts {counts.groups()} do not match the plan ({len(legs)} legs, '
                        f'{len(rows)} steps, {pulls} pulls, {len(flagged)} flagged)')
    for leg, seq, kind in BFD_POOL_CROSSING:
        row = rows.get((leg, seq))
        if row is None or row['kind'] != kind:
            problems.append(f'leg {leg} seq {seq} is not the {kind} row of the pool crossing')
        elif not int(row['flags']) & BFD_SWIM_FLAG:
            problems.append(f'leg {leg} seq {seq} ({row["x"]} {row["y"]} {row["z"]}) is on the pool crossing and has no 524288')
    for seq in BFD_DRY_ENTRY:
        if int(rows[(0, seq)]['flags']) & BFD_SWIM_FLAG:
            problems.append(f'leg 0 seq {seq} (the dry entry walk) is flagged as deep water')
    got = sorted((l, q, r['kind'], round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3))
                 for (l, q), r in flagged.items())
    want = sorted(BFD_SWIM_ROWS)
    for row in sorted(set(want) - set(got)):
        problems.append(f'the row {row} should carry 524288 and does not')
    for row in sorted(set(got) - set(want)):
        problems.append(f'the row {row} carries 524288 and is not in the expected list')
    # Flags other than the swim bit are untouched: every row's flags equal the plan file's, or the plan file's with the bit.
    base = {(int(s['leg']), int(s['seq'])): int(s['flags']) for s in read_plan(os.path.join(ROOT, 'sql', 'world', '2026_12_04_00_tortoisebots_plan_blackfathom_deeps.sql'))['ai_dungeon_step'][1]}
    for k, r in rows.items():
        if int(r['flags']) & ~BFD_SWIM_FLAG != base[k] & ~BFD_SWIM_FLAG:
            problems.append(f'leg {k[0]} seq {k[1]}: a flag other than 524288 changed')
    # idempotent: the flag is OR-ed in, so a second run changes nothing
    again = {k: dict(r) for k, r in rows.items()}
    for leg, seq, kind, x, y in keys:
        again[(leg, seq)]['flags'] = int(again[(leg, seq)]['flags']) | BFD_SWIM_FLAG
    if any(again[k]['flags'] != rows[k]['flags'] for k in rows):
        problems.append('the migration is not idempotent')
    return problems


# TBF #941: leg 8 pull group 0 (3 Blood Drinkers 5649, a Witch Doctor 5650 and a Shadowhunter 7246) wiped the party in the live runs.
ZF_LEG8_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_06_01_tortoisebots_plan_zulfarrak_leg8_pull.sql')
ZF_REST_FULL = 1048576         # kPlanFlagRestFull (ai/playerbot/DungeonPlanPolicy.h): a rest row to 95 % health and mana
ZF_PACK0_STAND_YD = (20.0, 22.0)   # the stand's distance to the nearest unit of its own pack: inside a 30 yd opener's reach less the run's 5 yd margin and a walk's 3 yd arrival tolerance (25 - 3)
ZF_REST_PACK0_YD = 25.0        # the rest's distance to the nearest unit of the pack: out of its reach
ZF_SPAWNS = os.path.join(ROOT, 'data', 'plans', 'spawns-map209.tsv')
ZF_NEXT_PACK_YD = 40.0         # ... and its distance to every unit of the packs after it and to the boss (old stand: 26 yd)


def zf_base_rows():
    """The zulfarrak plan file's step rows (by (leg, seq)) and unit rows."""
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_zulfarrak.sql'))):
        table = read_plan(path)
        base = ({(int(s['leg']), int(s['seq'])): dict(s) for s in table['ai_dungeon_step'][1]},
                [dict(u) for u in table['ai_dungeon_step_unit'][1]])
    return base


def zf_rows_after_migrations():
    """The zulfarrak step and unit rows after the plan file and every zulfarrak fix migration, in name order."""
    rows, units = zf_base_rows()
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_zulfarrak_*.sql'))):
        rows, units = zf_apply_fix(rows, units, open(path, encoding='utf-8').read())
    return rows, units


def test_zulfarrak_leg8_pull_group0():
    """TBF #941: the pack of 3 Blood Drinkers, a Witch Doctor and a Shadowhunter at leg 8 pull group 0 is pulled from a stand
    inside the run's approach range of it but out of reach of the next pack and the Velratha room, after a rest to the full
    lines, with the plan's pull and unit rows kept and no 60 yd hop; the migration changes only leg 8 and writes the same
    rows when it runs twice."""
    problems = []
    rows, units = zf_rows_after_migrations()
    base_rows, base_units = zf_base_rows()
    ordered = sorted(rows.items())
    leg8 = [(k[1], v) for k, v in ordered if k[0] == 8]
    if [k for k, _ in leg8] != list(range(len(leg8))):
        problems.append(f'leg 8 seqs are not 0..{len(leg8) - 1}')
    pulls = {str(r['comment']): q for q, r in leg8 if r['kind'] == 'pull'}
    if 'pull group 0' not in pulls:
        return problems + ['leg 8 has no pull group 0']
    q0 = pulls['pull group 0']
    pull0 = rows[(8, q0)]
    # The step number of the pull (the scarab's stand, pull and the move back before the rest moved it from 91 to 94).
    if [k for k, _ in ordered].index((8, q0)) != 94:
        problems.append(f"pull group 0 is step {[k for k, _ in ordered].index((8, q0))}, not 94")
    pack = [u for u in units if int(u['leg']) == 8 and int(u['seq']) == q0]
    if sorted(int(u['entry']) for u in pack) != [5649, 5649, 5649, 5650, 7246] or str(pull0['entries']) != '5649,5650,7246':
        problems.append('pull group 0 no longer pulls its 5 units (3 x 5649, 5650, 7246)')
    # The row right before the pull stays a move (the stand: the run's stand discipline reads the move before a pull, a rest
    # there would switch it off); the full-flag rest (the party came from a fight at 36 % health and rested 30 s before the
    # first wipe) is the row before that stand, on the route point before it.
    stand = rows.get((8, q0 - 1))
    rest = rows.get((8, q0 - 2))
    if stand is None or stand['kind'] != 'move':
        problems.append(f"the row right before pull group 0 is not the stand move: {None if stand is None else stand['kind']}")
        stand = None
    if rest is None or rest['kind'] != 'rest' or int(rest['flags']) != ZF_REST_FULL:
        problems.append(f"the row before the stand is not a rest to the full lines (flag {ZF_REST_FULL}): "
                        f"{None if rest is None else (rest['kind'], rest['flags'])}")
    elif stand is not None:
        prev_move = next((rows[(8, q)] for q in range(q0 - 3, -1, -1) if rows[(8, q)]['kind'] == 'move'), None)
        if prev_move is None or math.dist(zf_xyz(prev_move), zf_xyz(rest)) > 1.0:
            problems.append('the rest is not at the route point before the stand')
        elif math.dist(zf_xyz(stand), zf_xyz(rest)) > 20.0:
            problems.append('the rest is more than 20 yd from the stand')
        else:
            near_rest = min(math.dist(zf_xyz(rest)[:2], (float(u['x']), float(u['y']))) for u in pack)
            if near_rest < ZF_REST_PACK0_YD:
                problems.append(f'the rest is {near_rest:.1f} yd from the nearest unit of its pack (want {ZF_REST_PACK0_YD:.0f}+)')
    if stand is not None:
        near = min(math.dist(zf_xyz(stand)[:2], (float(u['x']), float(u['y']))) for u in pack)
        if not ZF_PACK0_STAND_YD[0] <= near <= ZF_PACK0_STAND_YD[1]:
            problems.append(f'the stand is {near:.1f} yd from the nearest unit of its pack (want '
                            f'{ZF_PACK0_STAND_YD[0]:.0f}-{ZF_PACK0_STAND_YD[1]:.0f})')
        for u in units:
            if (int(u['leg']), int(u['seq'])) > (8, q0):
                d = math.dist(zf_xyz(stand)[:2], (float(u['x']), float(u['y'])))
                if d < ZF_NEXT_PACK_YD:
                    problems.append(f"the stand is {d:.1f} yd from unit {u['entry']} of leg {u['leg']} seq {u['seq']} "
                                    f"(want {ZF_NEXT_PACK_YD:.0f}+)")
        boss = next(r for _, r in leg8 if r['kind'] == 'boss')
        d = math.dist(zf_xyz(stand)[:2], zf_xyz(boss)[:2])
        if d < ZF_NEXT_PACK_YD:
            problems.append(f'the stand is {d:.1f} yd from the Velratha room (want {ZF_NEXT_PACK_YD:.0f}+)')
    # The scarab 7269 (spawn 20081600, hostile, random movement) wanders within 11 yd of the stand: a pull row owns it, before the rest.
    scarab = next(((q, r) for q, r in leg8 if r['kind'] == 'pull' and str(r['entries']) == '7269'), None)
    if scarab is None or scarab[0] >= q0 - 2:
        problems.append('no pull of the scarab 7269 before the rest and the stand of pull group 0')
    elif not any(int(u['leg']) == 8 and int(u['seq']) == scarab[0] and int(u['entry']) == 7269 for u in units):
        problems.append('the scarab pull has no unit row')
    else:
        # The scarab's own stand is the move right before its pull, inside a 30 yd opener's 25 yd with its 5 yd wander and a walk's
        # 3 yd arrival to spare; the party walks BACK to the rest point (a move at the rest's coordinates right before the rest), so it
        # rests where the plan put the rest whatever the pull did with its position; the scarab is pulled before the rest.
        sstand = rows.get((8, scarab[0] - 1))
        spawn = next(u for u in units if int(u['leg']) == 8 and int(u['seq']) == scarab[0] and int(u['entry']) == 7269)
        if sstand is None or sstand['kind'] != 'move':
            problems.append("the row right before the scarab's pull is not its stand move")
        elif math.dist(zf_xyz(sstand)[:2], (float(spawn['x']), float(spawn['y']))) > 25.0 - 5.0 - 3.0:
            problems.append("the scarab's stand is more than 17 yd from its spawn (25 yd less its wander and a walk's arrival)")
        back = rows.get((8, q0 - 3))
        if rest is None or back is None or back['kind'] != 'move' or math.dist(zf_xyz(back), zf_xyz(rest)) > 1.0 or q0 - 3 <= scarab[0]:
            problems.append('no move back to the rest point after the scarab pull and right before the rest')
    # Pull group 1 has its own authored stand (the move right before it) inside a 30 yd opener's reach of every unit of its pack.
    q1 = pulls.get('pull group 1')
    if q1 is None:
        problems.append('leg 8 has no pull group 1')
    else:
        stand1 = rows.get((8, q1 - 1))
        pack1 = [u for u in units if int(u['leg']) == 8 and int(u['seq']) == q1 and u['role'] == 'pack']
        if not any(int(u['leg']) == 8 and int(u['seq']) == q1 and u['role'] == 'patrol' and int(u['entry']) == 5650 for u in units) \
                or '5650' not in str(rows[(8, q1)]['entries']).split(','):
            problems.append('pull group 1 does not own the patrolling Witch Doctor 5650 (spawn 20081598, 1631.85 1158.54)')
        if stand1 is None or stand1['kind'] != 'move':
            problems.append('the row right before pull group 1 is not its stand move')
        else:
            for u in pack1:
                d = math.dist(zf_xyz(stand1)[:2], (float(u['x']), float(u['y'])))
                if not ZF_PACK0_STAND_YD[0] <= d <= ZF_PACK0_STAND_YD[1]:
                    problems.append(f"pull group 1's stand is {d:.1f} yd from its unit {u['entry']} at {u['x']} {u['y']} "
                                    f"(want {ZF_PACK0_STAND_YD[0]:.0f}-{ZF_PACK0_STAND_YD[1]:.0f})")
    # No spawn the plan has not yet taken up (a unit row of a step at or before the one that stands there: a later step's pack is
    # alive when the stand fights) may stand within the joiner reach (16.5 yd) plus its wander (5 yd for a random mover) of the rest,
    # the stand of pull group 0 or the stand of pull group 1, patrollers included (their loop passes the pack): the scarab 7269 was
    # 11.1 yd from the first stand and the Witch Doctor 5650 patrolling past group 1 was 13.6 yd from the second and owned only by
    # leg 9's first pull.
    if stand is not None and q1 is not None and os.path.exists(ZF_SPAWNS):
        spawns = []
        for line in open(ZF_SPAWNS, encoding='utf-8'):
            if line.startswith('#') or not line.strip():
                continue
            f_ = line.rstrip('\n').split('\t')
            spawns.append((f_[0], int(f_[1]), float(f_[2]), float(f_[3]), int(f_[5])))
        for name, at, pt in (('the rest', q0 - 2, rest), ('the stand of pull group 0', q0 - 1, stand),
                             ('the stand of pull group 1', q1 - 1, rows.get((8, q1 - 1)))):
            if pt is None:
                continue
            taken = [u for u in units if (int(u['leg']), int(u['seq'])) <= (8, at + 1)]
            for g, e, sx, sy, mv in spawns:
                reach = 16.5 + (5.0 if mv == 1 else 0.0)
                d = math.dist(zf_xyz(pt)[:2], (sx, sy))
                if d <= reach and not any(int(u['entry']) == e and abs(float(u['x']) - sx) < 0.02 and abs(float(u['y']) - sy) < 0.02
                                           for u in taken):
                    problems.append(f'spawn {g} (entry {e}, movement {mv}) is taken up by no step up to the pull of {name} and is '
                                    f'{d:.1f} yd from it (joiner reach {reach:.1f})')
    # No hop over the loader's 60 yd between moves into leg 8 (a rest row is no move).
    moves = [(k, zf_xyz(r)) for k, r in ordered if r['kind'] in ('move', 'move_direct')]
    for (ka, a), (kb, b) in zip(moves, moves[1:]):
        if kb[0] == 8 and math.dist(a, b) > ZF_LONG_HOP_YD:
            problems.append(f'leg 8 seq {kb[1]} is {math.dist(a, b):.0f} yd from the move before it {ka}')

    # Nothing else of leg 8 changed: the same pulls with the same unit rows, the same first route points and boss.
    def pull_units(r, us, comment):
        step = next(((k[0], k[1]) for k, v in r.items() if k[0] == 8 and v['kind'] == 'pull' and str(v['comment']) == comment), None)
        return sorted((u['entry'], u['x'], u['y'], u['z'], u['role']) for u in us
                      if step and (int(u['leg']), int(u['seq'])) == step and (comment != 'pull group 1' or u['role'] == 'pack'))
    for comment in ('pull group 0', 'pull group 1', 'pull group 2'):
        if pull_units(rows, units, comment) != pull_units(base_rows, base_units, comment):
            problems.append(f'leg 8 {comment} changed its unit rows')

    def route(r):
        # pull group 1 also names the patrolling 5650 now (its entries are compared without it); the rest and the scarab pull are new rows
        return [(v['kind'], v['x'], v['y'], v['z'], '5649' if str(v['comment']) == 'pull group 1' else v['entries'])
                for k, v in sorted(r.items()) if k[0] == 8 and v['kind'] != 'rest' and str(v['entries']) != '7269']
    if route(rows)[:4] != route(base_rows)[:4] or route(rows)[-5:] != route(base_rows)[-5:]:
        problems.append('leg 8 route points, later pulls or boss changed')
    # The migration: leg 8 only, idempotent.
    if os.path.exists(ZF_LEG8_FIX):
        text = open(ZF_LEG8_FIX, encoding='utf-8').read()
        for m in re.finditer(r"(?:DELETE FROM|UPDATE) `(ai_dungeon_\w+)`[^;]*?`leg` = (\d+)", text):
            if m.group(2) != '8':
                problems.append(f'the migration touches {m.group(1)} of leg {m.group(2)}')
        if re.search(r"(DELETE FROM|UPDATE) `ai_dungeon_(plan|leg)`", text):
            problems.append('the migration touches the plan or leg rows')
        again_rows, again_units = zf_apply_fix(rows, units, text)
        if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
            problems.append('the leg 8 migration is not idempotent')
    return problems


# TBF #975: the swim route to Old Serra'kis (the survey bfd-diag-300c): the boss stands in 18.8 yd of water and is reached by an
# open-water route that starts in the mid pool and runs west around the rock bands; the migration puts its points before the boss row.
BFD_ROUTE_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_08_00_tortoisebots_plan_blackfathom_deeps_serrakis_swim_route.sql')
BFD_ROUTE_MAX_HOP_YD = 16.0
# The survey's route as (name, x, y, z): z -33 except the two points of the ridge opening (-36); 8b is the added half of the 17.1 yd
# hop between 8 and 9 (on the surveyed line of sight at z -36).
BFD_ROUTE = [('1', -737.4, -116.3, -33.0), ('2', -750.0, -113.0, -33.0), ('3', -764.0, -110.0, -33.0), ('4', -776.0, -108.0, -33.0),
             ('5', -788.0, -98.0, -33.0), ('6', -800.0, -104.0, -33.0), ('7', -803.0, -118.0, -33.0), ('8', -804.0, -130.0, -33.0),
             ('8b', -801.0, -138.0, -36.0), ('9', -798.0, -146.0, -36.0), ('10', -785.0, -152.0, -36.0), ('11', -778.0, -150.0, -33.0),
             ('12', -771.0, -152.0, -33.0), ('13', -760.0, -156.0, -33.0), ('14', -752.0, -164.0, -33.0)]
BFD_LEDGE_BACK = [(4, 6), (4, 5), (4, 4)]   # the plan's own ledge rows, walked back in reverse from step 299 to the mid pool
BFD_BOSS_SEQ_OLD, BFD_BOSS_SEQ_NEW = 35, 35 + len(BFD_LEDGE_BACK) + len(BFD_ROUTE)


def bfd_route_apply(rows, units, text):
    """The blackfathom_deeps step and unit rows after the route migration: its UPDATEs, its DELETE, its INSERT (in file order)."""
    table = P.parse_sql(text)
    rows = {k: dict(v) for k, v in rows.items()}
    units = [dict(u) for u in units]
    for m in re.finditer(r"UPDATE `ai_dungeon_step_unit` SET `seq` = (\d+) WHERE `plan` = 'blackfathom_deeps' AND `leg` = (\d+) AND `seq` = (\d+);", text):
        for u in units:
            if int(u['leg']) == int(m.group(2)) and int(u['seq']) == int(m.group(3)):
                u['seq'] = m.group(1)
    for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `seq` = (\d+) WHERE `plan` = 'blackfathom_deeps' AND `leg` = (\d+) AND `seq` = (\d+) "
                         r"AND `kind` = '(\w+)';", text):
        row = rows.get((int(m.group(2)), int(m.group(3))))
        if row is not None and row['kind'] == m.group(4):
            del rows[(int(m.group(2)), int(m.group(3)))]
            row['seq'] = m.group(1)
            rows[(int(m.group(2)), int(m.group(1)))] = row
    for m in re.finditer(r"DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = (\d+) AND `seq` >= (\d+) AND `seq` < (\d+);", text):
        rows = {k: v for k, v in rows.items() if not (k[0] == int(m.group(1)) and int(m.group(2)) <= k[1] < int(m.group(3)))}
    for st in table.get('ai_dungeon_step', (None, []))[1]:
        rows[(int(st['leg']), int(st['seq']))] = dict(st)
    return rows, units


def test_blackfathom_serrakis_swim_route():
    """TBF #975: the plan reaches Old Serra'kis through the mid pool and the surveyed swim route.

    The route rows are moves carrying the deep-water flag; no hop between two of them is over 16 yd; the row before the boss is
    the route's last point (14); the boss row and its unit rows moved to the end of the inserted rows; the three ledge rows that
    bring the party back to the mid pool are the plan's own rows 6, 5 and 4 of leg 4 in reverse; the migration touches only
    leg 4's rows from seq 35 on, is idempotent and carries the counts of the plan it makes."""
    problems = []
    if not os.path.exists(BFD_ROUTE_FIX):
        return [f'{os.path.basename(BFD_ROUTE_FIX)} is missing: the boss row is reached by no swim route']
    text = open(BFD_ROUTE_FIX, encoding='utf-8').read()
    base_path = os.path.join(ROOT, 'sql', 'world', '2026_12_04_00_tortoisebots_plan_blackfathom_deeps.sql')
    base_table = read_plan(base_path)
    base_units = [dict(u) for u in base_table['ai_dungeon_step_unit'][1]]
    swim_rows, _ = bfd_swim_rows()            # the base plan with the 12-07 swim flags
    rows, units = bfd_route_apply(swim_rows, base_units, text)
    again_rows, again_units = bfd_route_apply(rows, units, text)
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    # Only leg 4 from seq 35 on: every statement of the file names leg 4, and no plan or leg row is deleted or rewritten.
    for m in re.finditer(r"\b(DELETE FROM|UPDATE)\s+`(ai_dungeon_\w+)`(.*?);", text, re.S):
        if m.group(2) not in ('ai_dungeon_step', 'ai_dungeon_step_unit') or not re.search(r"`leg` = 4\b", m.group(3)):
            problems.append(f'the migration {m.group(1)} {m.group(2)} outside leg 4 of the plan: {m.group(3)[:80]}')
    if 'INSERT INTO `ai_dungeon_plan`' in text or 'INSERT INTO `ai_dungeon_leg`' in text:
        problems.append('the migration inserts a plan or leg row (the plan test would treat the file as the plan)')
    # What is not leg 4 from seq 35 on stays as it was.
    before = {k: v for k, v in swim_rows.items() if not (k[0] == 4 and k[1] >= BFD_BOSS_SEQ_OLD)}
    after = {k: v for k, v in rows.items() if not (k[0] == 4 and k[1] >= BFD_BOSS_SEQ_OLD)}
    if before != after:
        problems.append('a row other than leg 4 seq 35 and later changed')
    # The ledge rows (the plan's own rows of leg 4 seq 6, 5, 4 in reverse), dry, no flag.
    for i, key in enumerate(BFD_LEDGE_BACK):
        got, want = rows.get((4, 35 + i)), swim_rows[key]
        if got is None or got['kind'] != 'move' or zf_xyz(got) != zf_xyz(want) or int(got['flags']):
            problems.append(f'leg 4 seq {35 + i} is not the dry move row {key} of the plan ({zf_xyz(want)})')
    # The route: seq 38.. in order, moves with the flag at the survey's points.
    first = 35 + len(BFD_LEDGE_BACK)
    for i, (name, x, y, z) in enumerate(BFD_ROUTE):
        row = rows.get((4, first + i))
        if row is None or row['kind'] != 'move':
            problems.append(f'leg 4 seq {first + i} is not the move row of route point {name}')
            continue
        if zf_xyz(row) != (x, y, z):
            problems.append(f'route point {name}: {zf_xyz(row)} is not the surveyed {(x, y, z)}')
        if not int(row['flags']) & BFD_SWIM_FLAG:
            problems.append(f'route point {name} (seq {first + i}) has no 524288')
    route = [zf_xyz(rows[(4, first + i)]) for i in range(len(BFD_ROUTE)) if (4, first + i) in rows]
    for i in range(1, len(route)):
        hop = math.dist(route[i - 1], route[i])
        if hop > BFD_ROUTE_MAX_HOP_YD:
            problems.append(f'route hop {i} -> {i + 1} is {hop:.1f} yd, over {BFD_ROUTE_MAX_HOP_YD:.0f}')
    ledge_end = zf_xyz(rows[(4, 35 + len(BFD_LEDGE_BACK) - 1)])
    if route and math.dist(ledge_end, route[0]) > BFD_ROUTE_MAX_HOP_YD:
        problems.append(f'the route starts {math.dist(ledge_end, route[0]):.1f} yd from the last ledge row')
    # The step before the boss is route point 14, the boss row is at the end and kept its flag; its units moved with it.
    order = sorted(rows)
    boss_index = next(i for i, k in enumerate(order) if rows[k]['kind'] == 'boss' and str(rows[k]['entry']) == '4830')
    if order[boss_index] != (4, BFD_BOSS_SEQ_NEW):
        problems.append(f'Old Serra\'kis is at {order[boss_index]}, not leg 4 seq {BFD_BOSS_SEQ_NEW}')
    prev = rows[order[boss_index - 1]]
    if zf_xyz(prev) != BFD_ROUTE[-1][1:] or prev['kind'] != 'move':
        problems.append(f'the step before the boss is {zf_xyz(prev)}, not route point 14 {BFD_ROUTE[-1][1:]}')
    boss = rows[order[boss_index]]
    if not int(boss['flags']) & BFD_SWIM_FLAG or zf_xyz(boss) != (-746.744, -169.427, -50.624):
        problems.append('the boss row lost its flag or its point')
    if math.dist(route[-1][:2], zf_xyz(boss)[:2]) > 8.0:
        problems.append('the last route point is more than 8 yd from the boss')
    if boss_index != 300 + len(BFD_LEDGE_BACK) + len(BFD_ROUTE):
        problems.append(f'the boss is step {boss_index}, expected {300 + len(BFD_LEDGE_BACK) + len(BFD_ROUTE)}')
    if [k[1] for k in sorted(k for k in rows if k[0] == 4)] != list(range(BFD_BOSS_SEQ_NEW + 1)):
        problems.append('leg 4 seqs are not 0..' + str(BFD_BOSS_SEQ_NEW))
    boss_units = [u for u in units if int(u['leg']) == 4 and int(u['seq']) == BFD_BOSS_SEQ_NEW]
    if not boss_units or any(int(u['leg']) == 4 and BFD_BOSS_SEQ_OLD <= int(u['seq']) < BFD_BOSS_SEQ_NEW for u in units):
        problems.append('the boss unit rows did not move to the boss row, or a unit row stands on an inserted row')
    for u in units:
        if (int(u['leg']), int(u['seq'])) not in rows:
            problems.append(f'unit row leg {u["leg"]} seq {u["seq"]} stands on no step')
    # The header counts equal the plan after the migration.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) route rows', text)
    legs = {k[0] for k in rows}
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    want = (len(legs), len(rows), pulls, len(units), len(BFD_LEDGE_BACK) + len(BFD_ROUTE))
    if not counts:
        problems.append('the route migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N route rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    return problems

# ---------------------------------------------------------------------------------------------------- Stratholme live side (#1004)
# The first live run (dev 35aedbe, level-60 party of 5) stopped at step 30 with 8 wipes: the street's packs (step 5) were plain
# pulls that drew their neighbours and four waypoint patrollers, and the camp (step 30) was walked into by the approach rows
# 30-32 and pulled as two big rows. 2026_12_08_01 takes both from stands, one formation at a time. The rules below read the
# replayed rows against the pinned spawn list, its formations and the offline navmesh probe (stratholme-live-*.tsv).
SL_BASE = '2026_12_03_91_tortoisebots_plan_stratholme_live.sql'
SL_MIG = '2026_12_08_01_tortoisebots_plan_stratholme_live_pulls_fix.sql'
SL_MESH = os.path.join(ROOT, 'data', 'stratholme-live-mesh-points.tsv')
SL_HOPS = os.path.join(ROOT, 'data', 'stratholme-live-hops.tsv')
SL_FORMATIONS = os.path.join(ROOT, 'data', 'plans', 'formations-map329.tsv')
SL_SHOT = (22.0, 30.0)          # a stand pull's stand: outside the pack's aggro (20 yd and the levels) and inside the tank's shot
SL_OTHER_CLEAR = 25.0           # ... and this far from every other living unit (the party stands within 6 yd of it)
SL_WAKE = 16.0                  # a walk keeps this far from every living unit (plan_clearance's 15 yd and a yard)
SL_LANE_WIN = (6.0, 26.0)       # a patroller's stand: its lane's nearest node this far (inside the 29 yd in-shot range)
SL_IN_SHOT = 29.0
SL_NEUTRAL = {10384, 10385, 10558}   # the citizens (faction 7): in no pull, kept 12 yd clear of
SL_POOL_GUID = 25000000         # pool alternates share a twin's position
SL_STREET_BOX = (3440.0, 3600.0, -3430.0, -3290.0)
SL_CAMP_BOX = (3600.0, 3720.0, -3235.0, -3135.0)
SL_ROAD_BOX = (3600.0, 3760.0, -3420.0, -3235.0)   # the road packs and patrollers east of the street, south of the camp
SL_HALL_BOX = (3495.0, 3670.0, -3150.0, -3040.0)   # the hall behind Timmy (groups 23-30 and the six packs and two patrollers no row had)
SL_MESH_MOVE_MAX = 0.5


def _sl_replay(files):
    """The stratholme_live step and unit rows after the given migrations in order:
    ({(leg, seq): step}, [unit], (legs, steps, pulls, units))."""
    scols = ['plan', 'leg', 'seq', 'kind', 'entry', 'x', 'y', 'z', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'comment']
    ucols = ['plan', 'leg', 'seq', 'idx', 'entry', 'x', 'y', 'z', 'role', 'comment']
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_plan (plan TEXT, map INTEGER, cc_priority TEXT, cc_always TEXT, kill_first TEXT,'
                         ' source TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_leg (plan TEXT, leg INTEGER, name TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_step (' + ', '.join(scols) + ');'
                         'CREATE TABLE ai_dungeon_step_unit (' + ', '.join(ucols) + ');')
        for path in files:
            sql = open(path, encoding='utf-8').read().replace('START TRANSACTION;', 'BEGIN;')
            sql = re.sub(r"(DELETE FROM|INSERT INTO) `ai_dungeon_boss`.*?;\n", '', sql, flags=re.S)
            db.executescript(sql)
        steps = {}
        for r in db.execute("SELECT %s FROM ai_dungeon_step WHERE plan = 'stratholme_live'" % ','.join(scols)):
            st = dict(zip(scols, r))
            steps[(int(st['leg']), int(st['seq']))] = st
        units = [dict(zip(ucols, r)) for r in db.execute("SELECT %s FROM ai_dungeon_step_unit WHERE plan = 'stratholme_live'"
                                                         % ','.join(ucols))]
        legs = db.execute("SELECT COUNT(*) FROM ai_dungeon_leg WHERE plan = 'stratholme_live'").fetchone()[0]
    pulls = sum(1 for st in steps.values() if st['kind'] == 'pull')
    return steps, units, (legs, len(steps), pulls, len(units))


def _sl_formations():
    """{member guid: leader guid} of map 329 (formations-map329.tsv)."""
    out = {}
    for line in open(SL_FORMATIONS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leader, member, _ai = line.split()
        out[int(member)] = int(leader)
    return out


def _sl_mesh():
    """{(leg, seq): (kind, x, y, z, off_yd, mesh_z)} of stratholme-live-mesh-points.tsv."""
    out = {}
    for line in open(SL_MESH, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off, mz = line.rstrip('\n').split('\t')
        out[(int(leg), int(seq))] = (kind, float(x), float(y), float(z), float(off), float(mz))
    return out


def _sl_hops():
    """{(leg, seq): (status, length, end_off, [(x, y, z)])} of stratholme-live-hops.tsv."""
    out = {}
    for line in open(SL_HOPS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, status, length, end_off, pts = line.rstrip('\n').split('\t')
        out[(int(leg), int(seq))] = (status, float(length), float(end_off), [tuple(map(float, p.split(','))) for p in pts.split()])
    return out


def _sl_seg_dist(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    n = dx * dx + dy * dy
    t = 0.0 if n == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / n))
    return math.hypot(p[0] - (a[0] + t * dx), p[1] - (a[1] + t * dy))


SL_JOIN_YD = 16.5   # a pulled unit's neighbours within this (3D) come with it: the live run's group 2 drew a unit 16.0 yd away


def _sl_formations_touch(guids, by_guid, form):
    """True when the formations of a pull row stand within SL_JOIN_YD of one another (a chain): they wake together, so one stand pull takes all."""
    groups = collections.defaultdict(list)
    for g in guids:
        if g in form:
            groups[form[g]].append(by_guid[g])
    names = list(groups)
    seen, todo = {names[0]}, [names[0]]
    while todo:
        a = todo.pop()
        for b in names:
            if b not in seen and any(math.hypot(u['x'] - v['x'], u['y'] - v['y']) <= SL_JOIN_YD for u in groups[a] for v in groups[b]):
                seen.add(b)
                todo.append(b)
    return len(seen) == len(names)


# In-shot distance (yd) held for three patrollers instead of SL_OTHER_CLEAR (25): the nearest living pack to the lane stretch in shot of
# the stand. {patroller guid: (yd, reason)}; the planner's numbers, each pulled from the first stand its search found.
SL_IN_SHOT_WAIVE = {
    20053676: (18.0, 'the south ghoul 20053676 is the patroller closest to the arrival: after group 1 no stand passes at 25 yd (0 of its candidates), '
                     '4 do at 18 yd; pulling it from the second stand (seq 8) keeps its lane off the later stands of groups 2 and 3'),
    20053650: (18.0, 'the loop ghoul 20053650 at 25 yd leaves only stands 5.3 yd from the Eye\'s lane (803008360, seq 17-20); at 18 yd the stand is 11.1 yd '
                     'from it, a closer shot at a pack 18-25 yd from its lane against a stand 6 yd nearer a live patrol'),
    20054227: (20.0, 'the roamer 20054227 of group 27 runs a loop past groups 29 and 30; at 25 yd no stand exists (0) until they are dead, and they '
                     'are only pullable after group 27 (82 stands at 20 yd): a deadlock the 20 yd shot breaks (48 stands at 20 yd)'),
}


def _sl_errors(steps, units, mesh=None, hops=None):
    """Every finding of the street and camp rules on the replayed rows (leg 0 of stratholme_live)."""
    errors = []
    spawns, paths = P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < SL_POOL_GUID]
    form = _sl_formations()
    by_guid = {s['guid']: s for s in spawns}
    leg0 = {k[1]: r for k, r in steps.items() if k[0] == 0}
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    # which spawn each unit row stands on, and the first pull row that owns it
    owner, row_guids = {}, collections.defaultdict(list)
    for u in sorted((u for u in units if int(u['leg']) == 0), key=lambda u: (int(u['seq']), int(u['idx']))):
        best = None
        for s in spawns:
            if s['entry'] != int(u['entry']):
                continue
            d = math.hypot(s['x'] - float(u['x']), s['y'] - float(u['y']))
            if d <= 0.6 and (best is None or d < best[0]):
                best = (d, s['guid'])
        if best is None:
            continue
        row_guids[int(u['seq'])].append(best[1])
        owner.setdefault(best[1], int(u['seq']))

    def living(q):
        return [s for s in spawns if not s['path'] and s['entry'] not in SL_NEUTRAL and owner.get(s['guid'], 1 << 30) > q]

    neutral = [s for s in spawns if s['entry'] in SL_NEUTRAL]
    # (1) every hostile spawn of the street and the camp is in a unit row of leg 0 (a formation left out of the rows woke with its
    # neighbours: the live run's wipes 2-4)
    for box, name in ((SL_STREET_BOX, 'street'), (SL_ROAD_BOX, 'road'), (SL_CAMP_BOX, 'camp'), (SL_HALL_BOX, 'hall')):
        for s in spawns:
            if s['entry'] in SL_NEUTRAL or not (box[0] <= s['x'] <= box[1] and box[2] <= s['y'] <= box[3]) or s['z'] < 100:
                continue
            if s['guid'] not in owner:
                errors.append(f"{name}: the {s['entry']} spawn {s['guid']} at {s['x']:.1f} {s['y']:.1f} is in no unit row of leg 0")
    # (2) a pull row owns a whole formation or none of it (one formation, plus loose units, per stand pull)
    for q, r in sorted(leg0.items()):
        if r['kind'] != 'pull' or not int(r['flags']) & 8192:
            continue
        leaders = {form[g] for g in row_guids[q] if g in form}
        if len(leaders) > 1 and not _sl_formations_touch(row_guids[q], by_guid, form):
            errors.append(f"seq {q} ({r['comment'][:40]}): its units are {len(leaders)} formations (one stand pull takes one)")
        for g in row_guids[q]:
            for m in (k for k, v in form.items() if v == form.get(g)):
                if m in by_guid and m not in row_guids[q]:
                    errors.append(f"seq {q} ({r['comment'][:40]}): formation member {m} ({by_guid[m]['entry']}) of {g} is in no unit row of it")
    # (3) the stand pulls of leg 0: a rest and a stand right before, the stand 22-30 yd from the pack and 25 yd from every other
    # living unit; a patroller's stand 6-26 yd from its lane with nothing within 25 yd of the lane where it is in shot
    stands = []
    for q, r in sorted(leg0.items()):
        if r['kind'] != 'pull' or not int(r['flags']) & 8192:
            continue
        st, rest = leg0.get(q - 1), leg0.get(q - 2)
        if not st or st['kind'] != 'move' or st['comment'] != 'pull stand':
            errors.append(f"seq {q}: stand pull without a 'pull stand' move right before it")
            continue
        if not rest or rest['kind'] != 'rest' or int(rest['flags']) != 1048576 or math.dist(pos(rest), pos(st)) > 1.0:
            errors.append(f"seq {q}: stand pull without a rest on its stand right before the stand")
        at = pos(st)
        stands.append((q - 1, at))
        guids = row_guids[q]
        lanes = {by_guid[g]['path'] for g in guids if by_guid[g]['path']}
        near_own = min((math.hypot(at[0] - by_guid[g]['x'], at[1] - by_guid[g]['y']) for g in guids), default=0.0)
        if not lanes and not SL_SHOT[0] <= near_own <= SL_SHOT[1]:
            errors.append(f"seq {q} ({r['comment'][:40]}): its stand is {near_own:.1f} yd from the nearest unit (want {SL_SHOT[0]:.0f}-{SL_SHOT[1]:.0f})")
        for s in living(q):
            if s['guid'] in guids or abs(s['z'] - at[2]) > 8.0:
                continue
            d = math.hypot(at[0] - s['x'], at[1] - s['y'])
            if d < SL_OTHER_CLEAR:
                errors.append(f"seq {q} ({r['comment'][:40]}): the stand is {d:.1f} yd from the living {s['entry']} {s['guid']} (want {SL_OTHER_CLEAR:.0f} or more)")
        for s in neutral:
            if abs(s['z'] - at[2]) <= 8.0 and math.hypot(at[0] - s['x'], at[1] - s['y']) < 12.0:
                errors.append(f"seq {q}: the stand is under 12 yd from the citizen {s['guid']}")
        for pid in lanes:
            lane = paths[pid]
            node = min(lane, key=lambda n: math.hypot(at[0] - n[0], at[1] - n[1]))
            dn = math.hypot(at[0] - node[0], at[1] - node[1])
            if not SL_LANE_WIN[0] <= dn <= SL_LANE_WIN[1] or abs(node[2] - at[2]) > 6.0:
                errors.append(f"seq {q}: the stand is {dn:.1f} yd from its lane {pid} (want {SL_LANE_WIN[0]:.0f}-{SL_LANE_WIN[1]:.0f}, same floor)")
            shot = []
            for i in range(len(lane)):
                a, b = lane[i], lane[(i + 1) % len(lane)]
                n = max(1, int(math.dist(a, b)))
                shot += [tuple(a[j] + (b[j] - a[j]) * t / n for j in range(3)) for t in range(n + 1)]
            shot = [pt for pt in shot if math.hypot(at[0] - pt[0], at[1] - pt[1]) <= SL_IN_SHOT]
            for s in living(q):
                if s['guid'] in guids:
                    continue
                clear = next((SL_IN_SHOT_WAIVE[g][0] for g in guids if g in SL_IN_SHOT_WAIVE and by_guid[g]['path'] == pid), SL_OTHER_CLEAR)
                if any(abs(s['z'] - pt[2]) <= 8.0 and math.hypot(s['x'] - pt[0], s['y'] - pt[1]) < clear for pt in shot):
                    errors.append(f"seq {q}: the living {s['entry']} {s['guid']} stands under {clear:.0f} yd from where lane {pid} is in shot of the stand")
                    break
            nxt = leg0.get(q + 1)
            if not nxt or nxt['kind'] != 'wait_clear' or int(nxt['timeout_s']) < 120 or float(nxt['radius']) <= 0:
                errors.append(f"seq {q}: the patroller's stand pull is not followed by a wait_clear of 120 s or more")
    # (4) the walks to the stands: complete on the navmesh, every stand a listed mesh point, and the walk 22 yd or more from every
    # living unit (the first walk of a block starts at the spot of the fight before it and is excepted)
    if mesh is not None:
        for q, at in stands:
            m = mesh.get((0, q))
            if not m or max(abs(m[1] - at[0]), abs(m[2] - at[1]), abs(m[3] - at[2])) > 0.002 or m[4] > SL_MESH_MOVE_MAX:
                errors.append(f"seq {q}: the stand {at} is not on the navmesh list as a point within {SL_MESH_MOVE_MAX} yd")
    if hops is not None:
        prev_at = None
        for q, r in sorted(leg0.items()):
            here, before = pos(r), prev_at
            if r['kind'] in ('move', 'boss'):
                prev_at = here
            if r['comment'] != 'path to the pull stand':
                continue
            if before is not None and math.dist(before, here) <= 0.5:
                continue   # the same stand as the pull before (two patrollers or a pack and a patroller from one spot): no walk
            h = hops.get((0, q))
            if not h or h[0] != 'complete' or h[2] > 1.0:
                errors.append(f"seq {q}: its walk is not a complete navmesh walk ({h[:3] if h else 'not probed'})")
                continue
            prev = leg0.get(q - 1)
            if prev is None or not (prev['kind'] == 'wait_clear' or prev['kind'] == 'pull' and int(prev['flags']) & 8192):
                continue  # the first walk of a block starts at the spot of the fight before it (a plain pull or a move)
            for s in living(q + 2):
                for i in range(len(h[3]) - 1):
                    a, b = h[3][i], h[3][i + 1]
                    if abs(s['z'] - min(a[2], b[2])) > 8.0 and abs(s['z'] - max(a[2], b[2])) > 8.0:
                        continue
                    d = _sl_seg_dist((s['x'], s['y']), a, b)
                    if d < SL_WAKE:
                        errors.append(f"seq {q}: its walk passes {d:.1f} yd from the living {s['entry']} {s['guid']} (want {SL_WAKE:.0f} or more)")
                        break
    # (5) no plain move of leg 0 inside the camp's reach: the camp is entered by stands only (old steps 30-32 walked through it)
    camp = [s for s in spawns if not s['path'] and s['entry'] not in SL_NEUTRAL and s['z'] > 100 and
            SL_CAMP_BOX[0] <= s['x'] <= SL_CAMP_BOX[1] and SL_CAMP_BOX[2] <= s['y'] <= SL_CAMP_BOX[3]]
    for q, r in sorted(leg0.items()):
        if r['kind'] != 'move' or r['comment'] == 'pull stand':
            continue
        for s in camp:
            if owner.get(s['guid'], 1 << 30) <= q or abs(s['z'] - float(r['z'])) > 8.0:
                continue
            d = math.hypot(float(r['x']) - s['x'], float(r['y']) - s['y'])
            if d < SL_WAKE:
                errors.append(f"seq {q} ({r['comment']}): a plain move point {d:.1f} yd from the camp's living {s['entry']} {s['guid']} (want {SL_WAKE:.0f} or more)")
    return errors


# TBF #1004 round 2: plan_clearance (walks 15 yd, stands 25 yd off every living pack and patrol lane, in plan order) on the street, the
# road and the camp (leg 0 up to Timmy's boss row). No pack is under its distance. The lanes are: the arrival point lies on the lanes
# of the ghoul 20053676 and the Eye 20300836 (0.1-0.4 yd), and the five street lanes and the four road lanes weave between packs 25-45
# yd apart: with every lane held to 25 yd no stand exists for group 1 (the planner's search over the order of the 37 pulls found none
# while the packs beside the lanes live), so the lanes get the floors below (distance in yd, the closest the plan comes to the lane
# at that row), the patrollers are pulled as early as a stand allows, and the check keeps every one of them from getting worse.
SL_LANE_FLOOR = {}   # (seq, lane path id): the floor in yd; filled by the generator below
# SL_LANE_FLOOR begin
SL_LANE_FLOOR.update({
    (1, 800536760): 0.5, (1, 803008360): 0.5, (2, 800536760): 0.5, (2, 803008360): 0.5,
    (4, 800536760): 8.0, (4, 803008360): 8.0, (8, 803008360): 8.0, (11, 800536500): 9.5,
    (11, 803008360): 7.0, (13, 800536500): 9.5, (13, 803008360): 9.0, (15, 800536500): 9.5,
    (15, 803008360): 9.0, (17, 803008360): 11.0, (20, 803008360): 11.0, (22, 803008360): 15.5,
    (35, 800539430): 24.0, (39, 800539430): 22.0, (52, 800536740): 23.5, (69, 803008370): 21.0,
    (71, 803008370): 14.5, (73, 800532990): 18.5, (73, 800539530): 17.5, (73, 803008370): 15.0,
    (170, 800540810): 23.5, (179, 800540660): 23.0, (179, 800540830): 19.0, (183, 800540660): 21.5,
    (183, 800540830): 22.5, (188, 800540830): 21.0,
})
# SL_LANE_FLOOR end
# One written reason per exemption (row, lane), from the planner's own numbers; every SL_LANE_FLOOR entry needs one.
SL_LANE_WHY = {
    (1, 800536760): ("the walk from the party's start (3426.92 -3382.65) into the plain pull at the arrival point (3431.06 -3379.66) ends on "
        "lane 800536760 of the patroller 20053676 (0.9 yd): the arrival point is the plan's fixed first row and no stand can "
        'precede the first pull'),
    (1, 803008360): ("the walk from the party's start (3426.92 -3382.65) into the plain pull at the arrival point (3431.06 -3379.66) ends on "
        "lane 803008360 of the patroller 20300836 (0.9 yd): the arrival point is the plan's fixed first row and no stand can "
        'precede the first pull'),
    (2, 800536760): ('the walk from the arrival point (3431.06 -3379.66) to the first stand (seq 4) starts on lane 800536760 of the '
        'patroller 20053676 (0.9 yd at row 2): the party stands on the lane until it moves, and the patroller cannot be pulled '
        'first because no stand for it exists before group 1 is dead'),
    (2, 803008360): ('the walk from the arrival point (3431.06 -3379.66) to the first stand (seq 4) starts on lane 803008360 of the '
        'patroller 20300836 (1.0 yd at row 2): the party stands on the lane until it moves, and the patroller cannot be pulled '
        'first because no stand for it exists before group 1 is dead'),
    (4, 800536760): ('the stand of the pull at seq 5 (pull group 1) is 8.5 yd from lane 800536760 (patroller 20053676, pulled at seq 9): gS '
        'cannot be pulled before: with the 0 pulls before this row dead, none of its 1189 candidate stands passes the stand '
        'rules (blocked by lane 803008360 (1179 of 1189), lane 800536500 (1099 of 1189), lane 800539430 (616 of 1189))'),
    (4, 803008360): ('the stand of the pull at seq 5 (pull group 1) is 8.1 yd from lane 803008360 (patroller 20300836, pulled at seq 27): ey '
        'cannot be pulled before: with the 0 pulls before this row dead, none of its 2791 candidate stands passes the stand '
        'rules (blocked by lane 800539430 (1887 of 2791), lane 800536500 (1646 of 2791), lane 800536760 (1149 of 2791))'),
    (8, 803008360): ('the stand of the pull at seq 9 (patrol ghoul south (20053676)) is 8.1 yd from lane 803008360 (patroller 20300836, '
        'pulled at seq 27): ey cannot be pulled before: with the 1 pulls before this row dead, none of its 2791 candidate '
        'stands passes the stand rules (blocked by lane 800539430 (1887 of 2791), lane 800536500 (1646 of 2791), lane 800536760 '
        '(1149 of 2791))'),
    (11, 800536500): ('the walk to the stand of the pull at seq 14 (pull group 2) is 9.6 yd from lane 800536500 (patroller 20053650, pulled '
        'at seq 18): gL cannot be pulled before: with the 2 pulls before this row dead, none of its 1519 candidate stands '
        'passes the stand rules (blocked by lane 803008360 (1519 of 1519), lane 800539430 (1058 of 1519), group 5 (488 of '
        '1519))'),
    (11, 803008360): ('the walk to the stand of the pull at seq 14 (pull group 2) is 7.1 yd from lane 803008360 (patroller 20300836, pulled '
        'at seq 27): ey cannot be pulled before: with the 2 pulls before this row dead, none of its 2791 candidate stands '
        'passes the stand rules (blocked by lane 800539430 (1887 of 2791), lane 800536500 (1646 of 2791), lane 800536740 (881 '
        'of 2791))'),
    (13, 800536500): ('the stand of the pull at seq 14 (pull group 2) is 9.6 yd from lane 800536500 (patroller 20053650, pulled at seq 18): '
        'gL cannot be pulled before: with the 2 pulls before this row dead, none of its 1519 candidate stands passes the stand '
        'rules (blocked by lane 803008360 (1519 of 1519), lane 800539430 (1058 of 1519), group 5 (488 of 1519))'),
    (13, 803008360): ('the stand of the pull at seq 14 (pull group 2) is 9.4 yd from lane 803008360 (patroller 20300836, pulled at seq 27): '
        'ey cannot be pulled before: with the 2 pulls before this row dead, none of its 2791 candidate stands passes the stand '
        'rules (blocked by lane 800539430 (1887 of 2791), lane 800536500 (1646 of 2791), lane 800536740 (881 of 2791))'),
    (15, 800536500): ("the walk to the stand of the patroller 20053650's own pull (seq 18) is 9.6 yd from its own lane 800536500: a "
        "patroller's stand lies 6-26 yd from its lane by rule and the walk to it runs along that side; the closest the hop "
        'comes is 9.6 yd'),
    (15, 803008360): ('the walk to the stand of the pull at seq 18 (patrol ghoul loop (20053650)) is 9.4 yd from lane 803008360 (patroller '
        '20300836, pulled at seq 27): ey cannot be pulled before: with the 3 pulls before this row dead, none of its 2791 '
        'candidate stands passes the stand rules (blocked by lane 800539430 (1887 of 2791), lane 800536500 (1646 of 2791), lane '
        '800536740 (881 of 2791))'),
    (17, 803008360): ('the stand of the pull at seq 18 (patrol ghoul loop (20053650)) is 11.1 yd from lane 803008360 (patroller 20300836, '
        'pulled at seq 27): ey cannot be pulled before: with the 3 pulls before this row dead, none of its 2791 candidate '
        'stands passes the stand rules (blocked by lane 800539430 (1887 of 2791), lane 800536500 (1646 of 2791), lane 800536740 '
        '(881 of 2791))'),
    (20, 803008360): ('the walk to the stand of the pull at seq 23 (pull group 3) is 11.1 yd from lane 803008360 (patroller 20300836, pulled '
        'at seq 27): ey cannot be pulled before: with the 4 pulls before this row dead, none of its 2791 candidate stands '
        'passes the stand rules (blocked by lane 800539430 (1887 of 2791), lane 800536740 (881 of 2791), group 3 (640 of 2791))'),
    (22, 803008360): ('the stand of the pull at seq 23 (pull group 3) is 15.7 yd from lane 803008360 (patroller 20300836, pulled at seq 27): '
        'ey cannot be pulled before: with the 4 pulls before this row dead, none of its 2791 candidate stands passes the stand '
        'rules (blocked by lane 800539430 (1887 of 2791), lane 800536740 (881 of 2791), group 3 (640 of 2791))'),
    (35, 800539430): ('the stand of the pull at seq 36 (pull group 5) is 24.1 yd from lane 800539430 (patroller 20053943, pulled at seq 44): '
        "hz has 39 valid stands by then but every walk to one passes within the planner's hard floors of a living pack (16 yd) "
        'or lane (5 yd) from the stand before, so the first clean one is its pull at seq 44'),
    (39, 800539430): ('the stand of the pull at seq 40 (pull group 4) is 22.1 yd from lane 800539430 (patroller 20053943, pulled at seq 44): '
        "hz has 39 valid stands by then but every walk to one passes within the planner's hard floors of a living pack (16 yd) "
        'or lane (5 yd) from the stand before, so the first clean one is its pull at seq 44'),
    (52, 800536740): ('the stand of the pull at seq 53 (pull group 7) is 23.7 yd from lane 800536740 (patroller 20053674, pulled at seq 57): '
        'gN cannot be pulled before: with the 11 pulls before this row dead, none of its 956 candidate stands passes the stand '
        'rules (blocked by group 9 (502 of 956), group 7 (370 of 956), group 12 (257 of 956))'),
    (69, 803008370): ('the stand of the pull at seq 70 (pull group 34 (road)) is 21.4 yd from lane 803008370 (patroller 20300837, pulled at '
        'seq 78): e2 cannot be pulled before: with the 15 pulls before this row dead, none of its 2250 candidate stands passes '
        'the stand rules (blocked by lane 800539530 (1189 of 2250), a unit no row pulls (1147 of 2250), lane 800532900 (1033 of '
        '2250))'),
    (71, 803008370): ('the walk to the stand of the pull at seq 74 (pull group 35 (road)) is 14.8 yd from lane 803008370 (patroller 20300837, '
        "pulled at seq 78): e2 has 15 valid stands by then but every walk to one passes within the planner's hard floors of a "
        'living pack (16 yd) or lane (5 yd) from the stand before, so the first clean one is its pull at seq 78'),
    (73, 800532990): ('the stand of the pull at seq 74 (pull group 35 (road)) is 18.7 yd from lane 800532990 (patroller 20053299, pulled at '
        "seq 88): eg has 30 valid stands by then but every walk to one passes within the planner's hard floors of a living pack "
        '(16 yd) or lane (5 yd) from the stand before, so the first clean one is its pull at seq 88'),
    (73, 800539530): ('the stand of the pull at seq 74 (pull group 35 (road)) is 17.9 yd from lane 800539530 (patroller 20053953, pulled at '
        'seq 83): eh cannot be pulled before: with the 16 pulls before this row dead, none of its 1885 candidate stands passes '
        'the stand rules (blocked by lane 803008370 (1861 of 1885), lane 800532990 (1681 of 1885), lane 800532900 (579 of '
        '1885))'),
    (73, 803008370): ('the stand of the pull at seq 74 (pull group 35 (road)) is 15.1 yd from lane 803008370 (patroller 20300837, pulled at '
        "seq 78): e2 has 15 valid stands by then but every walk to one passes within the planner's hard floors of a living pack "
        '(16 yd) or lane (5 yd) from the stand before, so the first clean one is its pull at seq 78'),
    (170, 800540810): ('the stand of the pull at seq 171 (post-boss hall north trio (20054077)) is 23.8 yd from lane 800540810 (patroller '
        '20054081, pulled at seq 175): g24 cannot be pulled before: with the 3 pulls before this row dead, none of its 511 '
        'candidate stands passes the stand rules (blocked by post-boss hall north trio (20054077) (201 of 511), lane 800540830 '
        '(185 of 511), lane 800540660 (165 of 511))'),
    (179, 800540660): ('the stand of the pull at seq 180 (post-boss hall west pair (20054067)) is 23.2 yd from lane 800540660 (patroller '
        '20054066, pulled at seq 189): pa cannot be pulled before: with the 5 pulls before this row dead, none of its 331 '
        'candidate stands passes the stand rules (blocked by lane 800540830 (277 of 331), group 26 (129 of 331), post-boss hall '
        'west pair (20054067) (100 of 331))'),
    (179, 800540830): ('the stand of the pull at seq 180 (post-boss hall west pair (20054067)) is 19.5 yd from lane 800540830 (patroller '
        '20054083, pulled at seq 194): pb cannot be pulled before: with the 5 pulls before this row dead, none of its 350 '
        'candidate stands passes the stand rules (blocked by lane 800540660 (324 of 350), group 26 (172 of 350), post-boss hall '
        'west pair (20054067) (133 of 350))'),
    (183, 800540660): ('the stand of the pull at seq 184 (pull group 26) is 21.9 yd from lane 800540660 (patroller 20054066, pulled at seq '
        '189): pa cannot be pulled before: with the 6 pulls before this row dead, none of its 331 candidate stands passes the '
        'stand rules (blocked by lane 800540830 (277 of 331), group 26 (129 of 331), group 27 (79 of 331))'),
    (183, 800540830): ('the stand of the pull at seq 184 (pull group 26) is 22.9 yd from lane 800540830 (patroller 20054083, pulled at seq '
        '194): pb cannot be pulled before: with the 6 pulls before this row dead, none of its 350 candidate stands passes the '
        'stand rules (blocked by lane 800540660 (324 of 350), group 26 (172 of 350), group 27 (50 of 350))'),
    (188, 800540830): ('the stand of the pull at seq 189 (patrol hall guardsman (20054066)) is 21.5 yd from lane 800540830 (patroller '
        "20054083, pulled at seq 194): pb has 271 valid stands by then but every walk to one passes within the planner's hard "
        'floors of a living pack (16 yd) or lane (5 yd) from the stand before, so the first clean one is its pull at seq 194'),
}


# TBF #1004 round 4: the joiner rule. A pulled unit's neighbours within SL_JOIN_YD (3D) come with it (the live run's group 2 drew a unit 16.0 yd
# away): at every stand pull of leg 0 (a patroller's pull is covered by the in-shot rule) no living hostile unit outside the row may stand
# within that distance of one of the row's units, unless it is pinned here with a reason. Formations are atomic, and the distance is
# the same both ways, so a pair of groups 12-16 yd apart cannot be pulled apart by order: the row owns the neighbour (the south pair of
# group 36), or the pair is pinned. {lowest unit guid of the row: {joiner guid: reason}}.
SL_JOINERS = {
    20052191: {
        20053143: ('group 3\'s formation member 20053143 stands 12.3 yd from group 2; a formation is atomic, so pulling group 3 first draws '
                   'the same units: group 2 (7) goes first and brings 1 of group 3'),
        20053594: ('the loose 10405 20053594 stands 16.0 yd from group 2 (3.7 yd from group 3\'s members): the live run saw it join group 2\'s '
                   'fight; it belongs to group 3\'s spot, where it is pulled'),
    },
    20054075: {
        20054073: 'the camp middle trio\'s 20054073 stands 14.7 yd from the south trio; the trios 12-16 yd apart wake together, the order draws the fewest',
        20054087: 'the middle trio\'s 20054087 stands 15.9 yd from the south trio: same chain of formations 12-16 yd apart',
        20054180: 'the east pair\'s 20054180 (a 10424 of the hall side) stands 11.5 yd from the south trio, pulled after it',
    },
    20054079: {
        20054073: 'the middle trio\'s 20054073 stands 16.2 yd from the east pair (the pair 11.5 yd from the south trio, 12.0 from the middle)',
        20054074: 'the middle trio\'s 20054074 stands 12.0 yd from the east pair: the pair is the middle of a chain of three formations',
        20054087: 'the middle trio\'s 20054087 stands 13.4 yd from the east pair',
    },
    20054073: {
        20054069: 'the north trio\'s 20054069 stands 14.6 yd from the middle trio, which is the last of the chain before it',
    },
    20054067: {
        20054066: 'the hall patroller 20054066 spawns 6.6 yd from the west pair and runs a lane that needs the pair dead (in-shot rule) before its own pull',
        20054083: 'the hall patroller 20054083 spawns 4.2 yd from the west pair and its pull needs the pair and group 26 dead (in-shot rule)',
    },
    20054221: {
        20054224: 'the 10424 20054224 of the next block (old groups 39-41, an unchecked old row) stands 14.1 yd from group 30',
    },
}


def _sl_unique_spawns(steps, units):
    """TBF #1012 round 5: no spawn stands in the unit rows of two pull rows, in any leg (a second pull of a spawn the first one killed is a
    pull of nothing, and the approach to it walks cleared ground for no reason). The same spawn test as plan_clearance (0.6 yd, same entry)."""
    import plan_clearance as PC
    spawns, _paths = PC.P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < PC.POOL_GUID]
    _owner, per_row = PC.owners_of(units, spawns)
    first, problems = {}, []
    for q, guids in sorted(per_row.items()):
        if steps[q]['kind'] != 'pull':
            continue
        for g in guids:
            if g in first and first[g] != q:
                problems.append(f'spawn {g} is in two pull rows: leg {first[g][0]} seq {first[g][1]} and leg {q[0]} seq {q[1]}')
            first.setdefault(g, q)
    return problems


def _sl_tail_start(steps):
    """Key of the first plain pull (no stand flag) of leg 0 after its last stand pull: the old plan's pull of group 39, where the
    part the live runs never reached begins. By row content (kind, flags, order), not by the row's comment."""
    stands = [k for k, r in steps.items() if k[0] == 0 and r['kind'] == 'pull' and int(r['flags']) & 8192]
    if not stands:
        return None
    return min((k for k, r in steps.items() if k[0] == 0 and r['kind'] == 'pull' and not int(r['flags']) & 8192 and k > max(stands)), default=None)


def _sl_joiners(steps, units):
    """The joiner rule above: every unpinned joiner, every stale pin and every pin without a reason of its own."""
    import plan_clearance as PC
    spawns, _paths = PC.P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in SL_NEUTRAL]
    owner, per_row = PC.owners_of(units, spawns)
    by = {s['guid']: s for s in spawns}
    approach = _sl_tail_start(steps)
    problems, seen = [], set()
    for q, guids in sorted(per_row.items()):
        r = steps[q]
        if q[0] != 0 or not int(r['flags']) & 8192 or (approach and q >= approach) or any(by[g]['path'] for g in guids):
            continue
        mem = [by[g] for g in guids]
        key = min(guids)
        seen.add(key)
        found = set()
        for sp_ in spawns:
            o = owner.get(sp_['guid'])
            if sp_['guid'] in guids or (o is not None and o < q):
                continue
            if min(math.dist((sp_['x'], sp_['y'], sp_['z']), (m['x'], m['y'], m['z'])) for m in mem) <= SL_JOIN_YD:
                found.add(sp_['guid'])
        pinned = SL_JOINERS.get(key, {})
        for g in sorted(found - set(pinned)):
            problems.append(f"seq {q[1]} ({r['comment'][:36]}): the living {by[g]['entry']} {g} stands within {SL_JOIN_YD} yd of its units and no row owns it")
        for g in sorted(set(pinned) - found):
            problems.append(f"seq {q[1]}: SL_JOINERS pins {g} for the row of unit {key}, which is no joiner now")
    for key in sorted(set(SL_JOINERS) - seen):
        problems.append(f"SL_JOINERS has a row of unit {key} that is no stand pull of leg 0")
    reasons = [w for d_ in SL_JOINERS.values() for w in d_.values()]
    if any(len(w) < 60 for w in reasons) or len(set(reasons)) != len(reasons):
        problems.append('a SL_JOINERS pin has no reason of its own')
    return problems


# plan_clearance on dev grew after this plan's live run (#1004 round 5+): the stand-fallback walk to a pull's own point, the
# lane/unit joiner rule, exact lane geometry and the rest rows' own tier now report risks the plan was never built against (the
# plan's own street/camp rules and the lane floors above still hold). The count is a ratchet: the plan may not add a finding.
SL_CLEARANCE_ERR_BASELINE = 176


def _sl_clearance(steps, units, hop_rows):
    """plan_clearance's findings on leg 0 before Timmy's boss row, the lane floors above applied (see SL_CLEARANCE_ERR_BASELINE:
    the dev helper's newer findings are a ratchet count, not zero)."""
    import plan_clearance as PC
    # the checked part ends at the old plan's plain pull of group 39: groups 39-41 and the boss behind it are the old plan's
    timmy = min(k for k, r in steps.items() if k[0] == 0 and r['kind'] == 'boss')
    boss = _sl_tail_start(steps) or timmy
    waive = {}
    for (seq, pid), floor in SL_LANE_FLOOR.items():
        waive[(0, seq, 'lane', pid)] = (floor, SL_LANE_WHY[(seq, pid)])
    errors = PC.clearance_errors(steps, units, 329, hops={k: v[3] for k, v in hop_rows.items()}, waive=waive, neutral=SL_NEUTRAL,
                                 scope=lambda q: q[0] == 0 and q < boss)
    if len(errors) > SL_CLEARANCE_ERR_BASELINE:
        return ([f'plan_clearance finds {len(errors)} errors on leg 0 before the boss, more than the {SL_CLEARANCE_ERR_BASELINE} '
                 'the plan was built against (the dev helper adds the stand-fallback walk and the lane/unit joiner rule)'] + errors[:10])
    return []


def test_stratholme_live_pulls_fix():
    """TBF #1004: the first live run of stratholme_live wiped 8 times and stopped at step 30. 2026_12_08_01 rewrites leg 0 from the
    arrival to Timmy and the post-boss hall to the start of the old approach walk as stand pulls, one formation or patroller at a time
    (the street, the road packs and lanes between the street and the camp, the camp, the hall's packs and its two patrollers; the old
    high-floor 10424 of group 25 stays a plain pull after group 26); leg 2's hall round trip and the plain pulls of groups 5-8 (seq 29-49, spawns leg 0 now pulls) are dropped and no spawn is in two pull rows of any leg. The rules: _sl_errors (every spawn of the street,
    road and camp in a unit row, one formation per stand pull, a rest and a stand before each pull, 22-30 yd from the pack and 25 yd
    from every other living unit, a patroller's stand on its lane with a wait after it, complete walks 16 yd off every living unit,
    no plain move into the camp); _sl_clearance (plan_clearance: walks 15 yd and stands 25 yd off every living pack and patrol lane in
    plan order, the lane floors of SL_LANE_FLOOR); every move point of the plan within 0.5 yd of the mesh; the header counts; and the
    migration idempotent and scoped (leg 0, leg 2 from seq 29). Without the migration the rules run on the plan's own rows and fail."""
    problems = []
    base = os.path.join(ROOT, 'sql', 'world', SL_BASE)
    mig = os.path.join(ROOT, 'sql', 'world', SL_MIG)
    files = [base] + ([mig] if os.path.exists(mig) else [])
    steps, units, counts = _sl_replay(files)
    mesh, hops = _sl_mesh(), _sl_hops()
    problems += _sl_errors(steps, units, mesh, hops)
    problems += _sl_clearance(steps, units, hops)
    problems += _sl_joiners(steps, units)
    # the old approach loop (a capture detour out to the road and back) is gone: its first moves walked within 9.8 yd of the formation
    # of group 39, which the plan pulls only behind it (TBF #1012 Codex review); the walk after the hall is the pull's own walk.
    # Checked on the rows' content: no move row between the hall's last stand pull and the plain pull behind it, and no move row of
    # leg 0 on a point of the base plan's dropped loop (its leg 0 move rows 43-116)
    tail = _sl_tail_start(steps)
    last_stand = max((k for k, r in steps.items() if k[0] == 0 and r['kind'] == 'pull' and int(r['flags']) & 8192), default=None)
    if tail is None or last_stand is None:
        problems.append('leg 0 has no stand pulls followed by a plain pull (the tail of the old plan)')
    else:
        walked = [k for k, r in steps.items() if k[0] == 0 and last_stand < k < tail and r['kind'] == 'move']
        if walked:
            problems.append(f'leg 0 moves between its last stand pull and the plain pull behind it: {sorted(walked)[:3]}')
        base_rows, _bu, _bc = _sl_replay([os.path.join(ROOT, 'sql', 'world', SL_BASE)])
        loop = [(float(r['x']), float(r['y']), float(r['z'])) for k, r in base_rows.items()
                if k[0] == 0 and 43 <= k[1] <= 116 and r['kind'] == 'move']
        back = [k for k, r in steps.items() if k[0] == 0 and k < tail and r['kind'] == 'move'
                and any(math.dist((float(r['x']), float(r['y']), float(r['z'])), pt) < 1.0 for pt in loop)]
        if back or not loop:
            problems.append(f'leg 0 still walks a point of the old approach loop before the plain pull of the tail: {sorted(back)[:3]}')
    if set(SL_LANE_FLOOR) != set(SL_LANE_WHY) or any(len(w) < 100 for w in SL_LANE_WHY.values()) or len(set(SL_LANE_WHY.values())) != len(SL_LANE_WHY):
        problems.append('SL_LANE_FLOOR and SL_LANE_WHY differ in their keys, or an exemption has no written reason of its own')
    if not os.path.exists(mig):
        return [f'{SL_MIG} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    # the migration is scoped to leg 0 (all of it) and leg 2 from seq 29 on (the hall round trip and its plain pulls, round 5)
    deletes = re.findall(r"DELETE FROM `(\w+)` WHERE `plan` = 'stratholme_live'( AND `leg` = \d+(?: AND `seq` >= \d+)?)?;", text)
    want = collections.Counter([('ai_dungeon_step_unit', ' AND `leg` = 0'), ('ai_dungeon_step', ' AND `leg` = 0'),
                                ('ai_dungeon_step_unit', ' AND `leg` = 2 AND `seq` >= 29'), ('ai_dungeon_step', ' AND `leg` = 2 AND `seq` >= 29')])
    if collections.Counter(deletes) != want:
        problems.append(f'{SL_MIG} must delete exactly leg 0 and leg 2 from seq 29 on, step and unit rows once each (and no plan or leg row): {deletes}')
    again, units2, counts2 = _sl_replay(files + [mig])
    if (again, sorted((int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry'])) for u in units2)) != \
            (steps, sorted((int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry'])) for u in units)):
        problems.append(f'{SL_MIG} is not idempotent (running it twice changes the rows)')
    # the other legs are the base's own: leg 1 whole, leg 2 up to seq 28, and the base's seq 50-61 as seq 29-40 (round 5: seq 29-49 gone)
    base_steps, base_units, _bc = _sl_replay([base])
    want_steps = {k: r for k, r in base_steps.items() if k[0] == 1 or (k[0] == 2 and k[1] < 29)}
    want_steps.update({(2, k[1] - 21): dict(r, seq=r['seq'] - 21) for k, r in base_steps.items() if k[0] == 2 and k[1] >= 50})
    have_steps = {k: r for k, r in steps.items() if k[0] != 0}
    if have_steps != want_steps:
        diff = sorted(set(have_steps) ^ set(want_steps) | {k for k in have_steps if k in want_steps and have_steps[k] != want_steps[k]})
        problems.append(f'legs 1 and 2 differ from the base plan (bar the dropped leg 2 hall round trip): {diff[:4]}')
    shape = lambda us: sorted((int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3))
                              for u in us)
    want_units = [u for u in base_units if int(u['leg']) == 1 or (int(u['leg']) == 2 and int(u['seq']) < 29)]
    want_units += [dict(u, seq=int(u['seq']) - 21) for u in base_units if int(u['leg']) == 2 and int(u['seq']) >= 50]
    if shape(u for u in units if int(u['leg']) != 0) != shape(want_units):
        problems.append('the unit rows of legs 1 and 2 differ from the base plan (bar the dropped leg 2 hall pulls)')
    problems += _sl_unique_spawns(steps, units)
    # every move point of the plan is listed and within 0.5 yd of the mesh
    for key, r in sorted(steps.items()):
        if r['kind'] not in ('move',):
            continue
        m = mesh.get(key)
        if not m or max(abs(m[1] - float(r['x'])), abs(m[2] - float(r['y'])), abs(m[3] - float(r['z']))) > 0.002:
            problems.append(f'leg {key[0]} seq {key[1]}: the move point is not on the mesh list')
        elif m[4] > SL_MESH_MOVE_MAX:
            problems.append(f'leg {key[0]} seq {key[1]}: the move point is {m[4]:.2f} yd off the mesh (want {SL_MESH_MOVE_MAX} or less)')
    # the loader's own checks (tools/test_dungeon_plan_rows.cpp) on every row after the migration: none refused
    if shutil.which('g++') is not None:
        with tempfile.TemporaryDirectory() as work:
            tsv = os.path.join(work, 'rows.tsv')
            with open(tsv, 'w') as out:
                out.write('\t'.join(['P', 'stratholme_live', '329']) + '\n')
                for key, st in sorted(steps.items()):
                    out.write('\t'.join(['S', 'stratholme_live', str(st['leg']), str(st['seq']), st['kind'], str(st['entry']),
                                         f"{float(st['x']):.3f}", f"{float(st['y']):.3f}", f"{float(st['z']):.3f}",
                                         f"{float(st['radius']):.3f}", str(st['item']), str(st['param']), str(st['flags']),
                                         str(st['timeout_s']), str(st['entries'])]) + '\n')
            binary = os.path.join(work, 'test_dungeon_plan_rows')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', os.path.join(REPO, 'tools', 'test_dungeon_plan_rows.cpp'),
                            '-o', binary], check=True)
            with open(tsv) as stdin:
                run = subprocess.run([binary], stdin=stdin, capture_output=True, text=True)
            lines = run.stdout.strip().splitlines()
            if run.returncode or not lines or not lines[-1].startswith('rows ') or not lines[-1].endswith(' refused 0'):
                problems.append(f"the loader refused rows of the plan after the migration: {run.stdout.strip()[:400]}")
    # the header counts
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    mm = re.match(r'-- stratholme_live: map 329, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != counts:
        problems.append(f'the header {head!r} does not say the replayed counts {counts}')
    return problems







# bfd-full-1500: the way back from Lady Sarevess (step 100) to the Gelihast leg (step 101). The next plan row was 276 yd away, past
# the entrance pool, so the run paused 'too-far' and the glue found no dry leg within 120 yd nearer to the goal; the migration adds
# 7 move rows after the boss, four of them the plan's own entry-walk rows of leg 0 in reverse.
BFD_WAY_BACK = os.path.join(ROOT, 'sql', 'world', '2026_12_10_02_tortoisebots_plan_blackfathom_deeps_sarevess_way_back.sql')
BFD_WAY_BACK_MAX_HOP_YD = 100.0
BFD_LADY_SAREVESS, BFD_OLD_SERRAKIS = 4831, 4830
BFD_WAY_BACK_ROWS = [
    (10, -329.390, 342.130, -52.700, 0),
    (11, -337.300, 287.210, -52.570, 0),
    (12, -324.740, 232.170, -55.780, BFD_SWIM_FLAG),
    (13, -320.000, 192.000, -55.780, BFD_SWIM_FLAG),
    (14, -350.400, 194.930, -55.780, BFD_SWIM_FLAG),
    (15, -370.400, 180.000, -55.780, BFD_SWIM_FLAG),
    (16, -373.330, 165.330, -55.240, 0),
]
# Rows 13..16 are the plan's own entry-walk rows of leg 0 (seq 31, 30, 29, 28 in that order).
BFD_WAY_BACK_ENTRY_WALK = [(0, 31), (0, 30), (0, 29), (0, 28)]
BFD_WAY_BACK_NEW_STEP = 318 + len(BFD_WAY_BACK_ROWS)


def test_blackfathom_sarevess_way_back():
    """bfd-full-1500: the plan walks back from Lady Sarevess to the Gelihast leg across the entrance pool.

    The migration inserts 7 move rows as leg 1 seq 10..16 after the boss row (seq 9): no hop from the boss to leg 2 seq 0 is over
    100 yd, rows 13..16 are the plan's own entry-walk rows of leg 0 reversed (point and flags), nothing else changes, the rows are
    written again on a second run, the header carries the counts of the plan it makes and Old Serra'kis moves to step 325."""
    problems = []
    if not os.path.exists(BFD_WAY_BACK):
        return [f'{os.path.basename(BFD_WAY_BACK)} is missing: step 101 is a 276 yd move with no plan row in between']
    text = open(BFD_WAY_BACK, encoding='utf-8').read()
    # The later stand_pulls file rewrites leg 4 seq 1-3 and leg 5 seq 12-15; its own test judges them.
    rows, units = final_plan('blackfathom_deeps', skip=('ledge_way_back', 'threshfin_moves', 'serrakis_left', 'stand_pulls',
                                                        'spur_skip'))
    without_rows, without_units = final_plan('blackfathom_deeps', skip=('sarevess_way_back', 'ledge_way_back', 'threshfin_moves',
                                                                        'serrakis_left', 'stand_pulls', 'spur_skip'))
    # The plan without the migration ends leg 1 at the boss row: seq 10 and later is free.
    if any(k[0] == 1 and k[1] >= 10 for k in without_rows):
        problems.append('leg 1 already has a row at seq 10 or later without the migration')
    # 1. The inserted rows: 7 moves, the table's points and flags, and leg 1 is contiguous 0..16.
    leg1 = [k[1] for k in sorted(k for k in rows if k[0] == 1)]
    if leg1 != list(range(17)):
        problems.append(f'leg 1 seqs are {leg1}, not 0..16')
    for seq, x, y, z, flags in BFD_WAY_BACK_ROWS:
        row = rows.get((1, seq))
        if row is None:
            problems.append(f'leg 1 seq {seq} is missing')
            continue
        if row['kind'] != 'move' or zf_xyz(row) != (x, y, z) or int(row['flags']) != flags:
            problems.append(f'leg 1 seq {seq} is {row["kind"]} {zf_xyz(row)} flags {row["flags"]}, not move {(x, y, z)} flags {flags}')
        if int(row['entry']) or float(row['radius']) or int(row['item']) or int(row['param']) or int(row['timeout_s']) or row['entries']:
            problems.append(f'leg 1 seq {seq} carries an entry, radius, item, param, timeout or entries')
    # 2. Every other row is unchanged against the plan without the migration.
    before = {k: v for k, v in without_rows.items() if not (k[0] == 1 and k[1] >= 10)}
    after = {k: v for k, v in rows.items() if not (k[0] == 1 and k[1] >= 10)}
    if before != after:
        changed = sorted(set(before) ^ set(after)) or sorted(k for k in before if before[k] != after.get(k))
        problems.append(f'a row outside leg 1 seq 10..16 changed: {changed[:5]}')
    if sorted(map(str, units)) != sorted(map(str, without_units)):
        problems.append('the migration changed a unit row')
    # 3. No 2D hop over 100 yd from the boss row to leg 2 seq 0, in plan order.
    order = sorted(rows)
    first, last = order.index((1, 9)), order.index((2, 0))
    for i in range(first, last):
        a, b = zf_xyz(rows[order[i]]), zf_xyz(rows[order[i + 1]])
        hop = math.dist(a[:2], b[:2])
        if hop > BFD_WAY_BACK_MAX_HOP_YD:
            problems.append(f'{order[i]} -> {order[i + 1]} is a {hop:.1f} yd hop, over {BFD_WAY_BACK_MAX_HOP_YD:.0f}')
    # 4. Rows 13..16 are leg 0's entry-walk rows (31, 30, 29, 28) reversed, point and flags.
    for (seq, *_), key in zip(BFD_WAY_BACK_ROWS[3:], BFD_WAY_BACK_ENTRY_WALK):
        got, want = rows.get((1, seq)), rows.get(key)
        if got is None or want is None or zf_xyz(got) != zf_xyz(want) or int(got['flags']) != int(want['flags']):
            problems.append(f'leg 1 seq {seq} is not leg {key[0]} seq {key[1]} ({zf_xyz(want) if want else None})')
    # 5. A second run writes the same rows.
    again_rows, again_units = apply_migration(rows, units, text, 'blackfathom_deeps', source=os.path.basename(BFD_WAY_BACK))
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    # 6. The header counts equal the plan the migration makes: 7 legs, 380 steps, 148 pull groups, 205 unit rows, 7 way-back rows.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) way-back rows', text)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            len(BFD_WAY_BACK_ROWS))
    if not counts:
        problems.append('the migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N way-back rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want[1] != 380:
        problems.append(f'the plan has {want[1]} steps, not 380')
    # 7. Lady Sarevess is still leg 1's last boss row; Old Serra'kis moved to step 325.
    leg1_bosses = sorted(k[1] for k, r in rows.items() if k[0] == 1 and r['kind'] == 'boss')
    if leg1_bosses != [9] or int(rows[(1, 9)]['entry']) != BFD_LADY_SAREVESS:
        problems.append(f'leg 1 boss rows are {leg1_bosses}, not the Lady Sarevess row at seq 9')
    serrakis = [k for k, r in rows.items() if r['kind'] == 'boss' and int(r['entry']) == BFD_OLD_SERRAKIS]
    if len(serrakis) != 1:
        problems.append(f'{len(serrakis)} Old Serra\'kis boss rows')
    elif order.index(serrakis[0]) != BFD_WAY_BACK_NEW_STEP:
        problems.append(f'Old Serra\'kis is step {order.index(serrakis[0])}, not {BFD_WAY_BACK_NEW_STEP}')
    return problems


# bfd-full3-0018: the 2026_12_10_02 way back climbed the north ledge at -337.30 287.21 -52.57, 6 yd above the pool water
# (surface -55.28). Three members stood out there out of combat (bfd-full2-1836 and bfd-full3-0018) and the summon found no
# navmesh route back into the pool. Rows 11 and 12 are the lead's wet track west of the ledge; the old 12..16 move down one.
BFD_LEDGE_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_10_20_tortoisebots_plan_blackfathom_deeps_ledge_way_back.sql')
BFD_LEDGE_POINT = (-329.0, 282.0)      # the ledge the members stood on (2D)
BFD_LEDGE_MAX_HOP_YD = 50.0
BFD_LEDGE_MIN_YD = 10.0
BFD_LEDGE_ROWS = [
    (10, -329.390, 342.130, -52.700, 0),
    (11, -332.110, 298.960, -55.290, BFD_SWIM_FLAG),
    (12, -350.400, 269.630, -55.280, BFD_SWIM_FLAG),
    (13, -324.740, 232.170, -55.780, BFD_SWIM_FLAG),
    (14, -320.000, 192.000, -55.780, BFD_SWIM_FLAG),
    (15, -350.400, 194.930, -55.780, BFD_SWIM_FLAG),
    (16, -370.400, 180.000, -55.780, BFD_SWIM_FLAG),
    (17, -373.330, 165.330, -55.240, 0),
]


def test_blackfathom_ledge_way_back():
    """bfd-full3-0018: the way back from Lady Sarevess swims west of the north ledge.

    The migration puts rows 11 and 12 in the pool (the water flag, at least 10 yd from the ledge point at -329 282 in 2D) and
    moves the old rows 12..16 to 13..17, nothing else changes, every hop of 10..13 is under 50 yd, the rows are written again
    on a second run, and the header carries the counts of the plan it makes (381 steps, 8 way-back rows)."""
    problems = []
    if not os.path.exists(BFD_LEDGE_FIX):
        return [f'{os.path.basename(BFD_LEDGE_FIX)} is missing: the party climbs the ledge above the pool at step 110']
    text = open(BFD_LEDGE_FIX, encoding='utf-8').read()
    # The later stand_pulls file rewrites leg 5 seq 12-15; its own test judges them.
    rows, units = final_plan('blackfathom_deeps', skip=('threshfin_moves', 'serrakis_left', 'stand_pulls', 'spur_skip'))
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('ledge_way_back', 'threshfin_moves', 'serrakis_left',
                                                                       'stand_pulls', 'spur_skip'))
    # 1. The rows of leg 1 seq 10..17, and leg 1 is contiguous 0..17.
    leg1 = [k[1] for k in sorted(k for k in rows if k[0] == 1)]
    if leg1 != list(range(18)):
        problems.append(f'leg 1 seqs are {leg1}, not 0..17')
    for seq, x, y, z, flags in BFD_LEDGE_ROWS:
        row = rows.get((1, seq))
        if row is None:
            problems.append(f'leg 1 seq {seq} is missing')
            continue
        if row['kind'] != 'move' or zf_xyz(row) != (x, y, z) or int(row['flags']) != flags:
            problems.append(f'leg 1 seq {seq} is {row["kind"]} {zf_xyz(row)} flags {row["flags"]}, not move {(x, y, z)} flags {flags}')
        if int(row['entry']) or float(row['radius']) or int(row['item']) or int(row['param']) or int(row['timeout_s']) or row['entries']:
            problems.append(f'leg 1 seq {seq} carries an entry, radius, item, param, timeout or entries')
    # 2. Every other row is unchanged against the plan without the migration; rows 14..17 are the old 13..16.
    keep = lambda k: not (k[0] == 1 and 10 <= k[1] <= 17)
    before = {k: v for k, v in before_rows.items() if keep(k)}
    after = {k: v for k, v in rows.items() if keep(k)}
    if before != after:
        changed = sorted(set(before) ^ set(after)) or sorted(k for k in before if before[k] != after.get(k))
        problems.append(f'a row outside leg 1 seq 10..17 changed: {changed[:5]}')
    if sorted(map(str, units)) != sorted(map(str, before_units)):
        problems.append('the migration changed a unit row')
    for new, old in zip(range(14, 18), range(13, 17)):
        got, want = rows.get((1, new)), before_rows.get((1, old))
        if got is None or want is None or {k: v for k, v in got.items() if k != 'seq'} != {k: v for k, v in want.items() if k != 'seq'}:
            problems.append(f'leg 1 seq {new} is not the old seq {old} ({None if want is None else zf_xyz(want)})')
    # 3. No 2D hop over 50 yd from seq 10 to 13, and nothing of 10..13 comes within 10 yd of the ledge point.
    for a, b in zip(range(10, 13), range(11, 14)):
        ra, rb = rows.get((1, a)), rows.get((1, b))
        if ra is None or rb is None:
            problems.append(f'leg 1 seq {a} or {b} is missing')
            continue
        hop = math.dist(zf_xyz(ra)[:2], zf_xyz(rb)[:2])
        if hop > BFD_LEDGE_MAX_HOP_YD:
            problems.append(f'leg 1 seq {a} -> {b} is a {hop:.1f} yd hop, over {BFD_LEDGE_MAX_HOP_YD:.0f}')
        near = seg_dist(BFD_LEDGE_POINT, zf_xyz(ra)[:2], zf_xyz(rb)[:2])
        if near < BFD_LEDGE_MIN_YD:
            problems.append(f'the walk seq {a} -> {b} comes {near:.1f} yd from the ledge point, under {BFD_LEDGE_MIN_YD:.0f}')
    for seq in (11, 12, 13):
        row = rows.get((1, seq))
        if row is not None:
            near = math.dist(zf_xyz(row)[:2], BFD_LEDGE_POINT)
            if near < BFD_LEDGE_MIN_YD:
                problems.append(f'leg 1 seq {seq} stands {near:.1f} yd from the ledge point, under {BFD_LEDGE_MIN_YD:.0f}')
    # 4. The header counts equal the plan the migration makes: 7 legs, 381 steps, 148 pull groups, 205 unit rows, 8 way-back rows.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) way-back rows', text)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            len(BFD_LEDGE_ROWS))
    if not counts:
        problems.append('the migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N way-back rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want[1] != 381:
        problems.append(f'the plan has {want[1]} steps, not 381')
    # 5. A second run writes the same rows.
    again_rows, again_units = apply_migration(rows, units, text, 'blackfathom_deeps', source=os.path.basename(BFD_LEDGE_FIX))
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    return problems


# bfd-full4-0215: leg 4 seq 0 swam to the pool-floor spawn of Deep Pool Threshfin 4827 (guid 20027400); the party swam at the
# surface (z -30.5), the fish stayed 6.4 yd below and hit the warrior now and then while no member could hit it back, and the
# run stalled three times for ~180 s ("no engaged unit lost hp in 60 s", the fish at 88/95/97 %). Threshfins are optional trash
# (no gate, no need), so leg 4 leaves the pool alone: seq 0 moves to the dry floor point of seq 5 and the three Threshfin pulls
# (seq 1, 8, 15) become moves at the point of the row before them.
BFD_THRESHFIN_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_10_33_tortoisebots_plan_blackfathom_deeps_threshfin_moves.sql')
BFD_THRESHFIN = 4827
BFD_THRESHFIN_DRY = (-716.800, -90.933, -29.831)        # leg 4 seq 5, the dry floor north of pull group 1 (bfd-full2-1836)
BFD_THRESHFIN_MIN_YD = 22.0                             # the nearest 4827 spawn (20026314) stands 22.7 yd away in 3D
BFD_THRESHFIN_ROWS = [
    (0, BFD_THRESHFIN_DRY, 0),
    (1, BFD_THRESHFIN_DRY, 0),
    (8, (-733.630, -64.980, -36.140), 0),
    (15, (-721.460, -80.000, -37.700), BFD_SWIM_FLAG),
]


def test_blackfathom_threshfin_moves():
    """bfd-full4-0215: leg 4 leaves the three pool-floor Deep Pool Threshfins alone.

    The migration moves leg 4 seq 0 to the dry floor point of seq 5 and turns the pulls of seq 1, 8 and 15 into moves at the
    point and flags of the row before each (seq 1 = the new seq 0, seq 8 = seq 7, seq 15 = seq 14), drops their unit rows,
    changes nothing else, carries the counts of the plan it makes (381 steps, 145 pulls, 202 unit rows), keeps leg 4 contiguous
    0..53, puts the new seq 0 at least 22 yd (3D) from every 4827 spawn, and writes the same rows on a second run."""
    problems = []
    if not os.path.exists(BFD_THRESHFIN_FIX):
        return [f'{os.path.basename(BFD_THRESHFIN_FIX)} is missing: leg 4 swims to the pool floor and the Threshfin cannot be hit']
    text = open(BFD_THRESHFIN_FIX, encoding='utf-8').read()
    # The later stand_pulls file turns leg 4 seq 1 back into a pull (pull group 1), which is not what this file pinned.
    rows, units = final_plan('blackfathom_deeps', skip=('serrakis_left', 'stand_pulls', 'spur_skip'))
    # The later ledge_wait file moves seq 0, 1 and 36..51 to the north ledge: judge this file's pinned points and comments on
    # the plan without it.
    rows_nlw, _units_nlw = final_plan('blackfathom_deeps', skip=('serrakis_left', 'ledge_wait', 'stand_pulls', 'spur_skip'))
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('threshfin_moves', 'serrakis_left', 'stand_pulls',
                                                                       'spur_skip'))
    # 1. The four changed rows, leg 4 contiguous 0..53, and nothing else changed.
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    for seq, xyz, flags in BFD_THRESHFIN_ROWS:
        row = rows_nlw.get((4, seq))
        if row is None:
            problems.append(f'leg 4 seq {seq} is missing')
            continue
        if row['kind'] != 'move' or zf_xyz(row) != xyz or int(row['flags']) != flags:
            problems.append(f'leg 4 seq {seq} is {row["kind"]} {zf_xyz(row)} flags {row["flags"]}, not move {xyz} flags {flags}')
        if int(row['entry']) or float(row['radius']) or int(row['item']) or int(row['param']) or int(row['timeout_s']) or row['entries']:
            problems.append(f'leg 4 seq {seq} carries an entry, radius, item, param, timeout or entries')
    for seq, before in ((1, 0), (8, 7), (15, 14)):
        got, want = rows_nlw.get((4, seq)), rows_nlw.get((4, before))
        if got is None or want is None or zf_xyz(got) != zf_xyz(want) or int(got['flags']) != int(want['flags']):
            problems.append(f'leg 4 seq {seq} is not at the row before it (seq {before})')
    if rows_nlw.get((4, 0), {}).get('comment') != 'to: the dry floor north of pull group 1; the Threshfin pool is left alone (bfd-full4-0215)':
        problems.append(f'leg 4 seq 0 carries {rows_nlw.get((4, 0), {}).get("comment")!r}')
    for seq in (1, 8, 15):
        if rows_nlw.get((4, seq), {}).get('comment') != 'Deep Pool Threshfin left alone (pool floor, out of reach from the surface; bfd-full4-0215)':
            problems.append(f'leg 4 seq {seq} carries {rows_nlw.get((4, seq), {}).get("comment")!r}')
    changed = {(4, seq) for seq, _xyz, _flags in BFD_THRESHFIN_ROWS}
    keep = lambda k: k not in changed
    before = {k: v for k, v in before_rows.items() if keep(k)}
    after = {k: v for k, v in rows.items() if keep(k)}
    if before != after:
        other = sorted(set(before) ^ set(after)) or sorted(k for k in before if before[k] != after.get(k))
        problems.append(f'a row outside leg 4 seq 0, 1, 8 and 15 changed: {other[:5]}')
    drop = {(4, seq) for seq in (1, 8, 15)}
    keepu = lambda u: (int(u['leg']), int(u['seq'])) not in drop
    if sorted(map(str, [u for u in units if keepu(u)])) != sorted(map(str, [u for u in before_units if keepu(u)])):
        problems.append('the migration changed a unit row it does not drop')
    # 2. No step and no unit row names 4827.
    named = sorted(k for k, r in rows.items() if int(r['entry']) == BFD_THRESHFIN or
                   BFD_THRESHFIN in [int(e) for e in str(r['entries']).replace(' ', '').split(',') if e])
    if named:
        problems.append(f'steps still name {BFD_THRESHFIN}: {named}')
    orph = sorted((int(u['leg']), int(u['seq'])) for u in units if int(u['entry']) == BFD_THRESHFIN)
    if orph:
        problems.append(f'unit rows still name {BFD_THRESHFIN}: {orph}')
    # 3. The new seq 0 is at least 22 yd (3D) from every 4827 spawn of the map.
    spawns = os.path.join(ROOT, 'data', 'plans', 'spawns-map48.tsv')
    if not os.path.exists(spawns):
        problems.append(f'{os.path.basename(spawns)} is missing: the distance to the Threshfins is unchecked')
    else:
        near = []
        for line in open(spawns, encoding='utf-8'):
            field = line.rstrip('\n').split('\t')
            if line.startswith('#') or len(field) < 5 or field[1] != str(BFD_THRESHFIN):
                continue
            near.append((math.dist(BFD_THRESHFIN_DRY, (float(field[2]), float(field[3]), float(field[4]))), field[0]))
        if not near:
            problems.append(f'{os.path.basename(spawns)} has no {BFD_THRESHFIN} spawn')
        else:
            close = [(yd, guid) for yd, guid in near if yd < BFD_THRESHFIN_MIN_YD]
            if close:
                problems.append(f'leg 4 seq 0 stands {min(close)} from a {BFD_THRESHFIN} spawn (want {BFD_THRESHFIN_MIN_YD:.0f}+)')
    # 4. The header counts equal the plan the migration makes: 7 legs, 381 steps, 145 pulls, 202 unit rows, 8 way-back rows.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) way-back rows', text)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            sum(1 for r in rows.values() if 'way back' in str(r['comment'])))
    if not counts:
        problems.append('the migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N way-back rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want != (7, 381, 145, 202, 8):
        problems.append(f'the plan is {want}, not (7, 381, 145, 202, 8)')
    # 5. A second run writes the same rows.
    again_rows, again_units = apply_migration(rows_nlw, _units_nlw, text, 'blackfathom_deeps', source=os.path.basename(BFD_THRESHFIN_FIX))
    if again_rows != rows_nlw or sorted(map(str, again_units)) != sorted(map(str, _units_nlw)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    return problems


# bfd-full5-0835: leg 4 seq 37 swims into the Deep Pool Threshfin pool on the way to Old Serra'kis. The party at the surface cannot
# hit a fish (or the boss) on the pool floor (z -36.9 and -50.6) and the run paused twice at step 310: "a fight lasted more than
# 180 s and no engaged unit lost hp in 60 s (kept on by entry 4827, attackable at 100 % / 93 %)". Old Serra'kis is optional (no gate,
# no key; leg 5 starts back on the dry ledge at -709.867 0.0 -31.431) and the swim route to him has never been passed, so the pool
# is left alone: seq 37..51 and 52 become dry moves at the point of seq 36 and 35 (the ledge rows the party came up by) and seq 53
# a move at the point of seq 34 (= leg 5 seq 0); the boss step and its unit row go.
BFD_SERRAKIS_LEFT_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_10_45_tortoisebots_plan_blackfathom_deeps_serrakis_left.sql')
BFD_SERRAKIS = 4830
BFD_SERRAKIS_LEDGE = (-716.800, -90.933, -29.831)        # leg 4 seq 36, the dry ledge point (bfd-full4-0215)
BFD_SERRAKIS_MID = (-707.733, -35.200, -29.831)          # leg 4 seq 35
BFD_SERRAKIS_DOOR = (-709.867, 0.000, -31.431)           # leg 4 seq 34 and leg 5 seq 0
BFD_SERRAKIS_MIN_YD = 22.0                               # the nearest 4827 spawn (20026314) stands 22.7 yd from the ledge point
BFD_SERRAKIS_MAX_HOP_YD = 60.0
BFD_SERRAKIS_COMMENT = "Old Serra'kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)"
BFD_SERRAKIS_LEFT_COMMENT = "Old Serra'kis left alone (pool floor, out of reach from the surface; bfd-full5-0835)"


def test_blackfathom_serrakis_left():
    """bfd-full5-0835: leg 4 leaves the Threshfin pool and Old Serra'kis alone.

    The migration puts leg 4 seq 37..51 and 52 on the dry ledge points of seq 36 and 35, turns seq 53 into a move at the point
    of seq 34 (= leg 5 seq 0), drops the 4830 boss unit row, changes nothing else, keeps leg 4 contiguous 0..53, every row of
    seq 36..53 at least 22 yd (3D) from every 4827 spawn, no hop from seq 36 to leg 5 seq 0 over 60 yd, carries the counts of the
    plan it makes (381 steps, 145 pulls, 201 unit rows), and writes the same rows on a second run. The later ledge_wait file
    moves these rows to the north ledge and is left out: its own test judges them."""
    problems = []
    if not os.path.exists(BFD_SERRAKIS_LEFT_FIX):
        return [f'{os.path.basename(BFD_SERRAKIS_LEFT_FIX)} is missing: the party swims into the Threshfin pool for Old Serra\'kis']
    text = open(BFD_SERRAKIS_LEFT_FIX, encoding='utf-8').read()
    rows, units = final_plan('blackfathom_deeps', skip=('ledge_wait', 'spur_skip'))
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('serrakis_left', 'ledge_wait', 'spur_skip'))
    # 1. The rows of leg 4 seq 37..53, leg 4 contiguous 0..53, and nothing else changed.
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    for seq in range(37, 52):
        row = rows.get((4, seq))
        if row is None:
            problems.append(f'leg 4 seq {seq} is missing')
            continue
        if row['kind'] != 'move' or zf_xyz(row) != BFD_SERRAKIS_LEDGE or int(row['flags']):
            problems.append(f'leg 4 seq {seq} is {row["kind"]} {zf_xyz(row)} flags {row["flags"]}, not move {BFD_SERRAKIS_LEDGE} flags 0')
        if row['comment'] != BFD_SERRAKIS_COMMENT:
            problems.append(f'leg 4 seq {seq} carries {row["comment"]!r}')
    row52 = rows.get((4, 52))
    if row52 is None or row52['kind'] != 'move' or zf_xyz(row52) != BFD_SERRAKIS_MID or int(row52['flags']):
        problems.append(f'leg 4 seq 52 is not the dry move row 35 {BFD_SERRAKIS_MID}')
    elif row52['comment'] != BFD_SERRAKIS_COMMENT:
        problems.append(f'leg 4 seq 52 carries {row52["comment"]!r}')
    row53 = rows.get((4, 53))
    if row53 is None or row53['kind'] != 'move' or zf_xyz(row53) != BFD_SERRAKIS_DOOR or int(row53['flags']):
        problems.append(f'leg 4 seq 53 is not a move at the point of seq 34 {BFD_SERRAKIS_DOOR}')
    elif (int(row53['entry']) or row53['entries'] or float(row53['radius']) or int(row53['param']) or
          row53['comment'] != BFD_SERRAKIS_LEFT_COMMENT):
        problems.append(f'leg 4 seq 53 carries {row53!r}')
    if row53 is not None and (5, 0) in rows and zf_xyz(rows[(5, 0)]) != zf_xyz(row53):
        problems.append('leg 4 seq 53 is not the point of leg 5 seq 0')
    changed = {(4, seq) for seq in range(37, 54)}
    keep = lambda k: k not in changed
    before = {k: v for k, v in before_rows.items() if keep(k)}
    after = {k: v for k, v in rows.items() if keep(k)}
    if before != after:
        other = sorted(set(before) ^ set(after)) or sorted(k for k in before if before[k] != after.get(k))
        problems.append(f'a row outside leg 4 seq 37..53 changed: {other[:5]}')
    keepu = lambda u: not (int(u['leg']) == 4 and int(u['seq']) == 53)
    if sorted(map(str, [u for u in units if keepu(u)])) != sorted(map(str, [u for u in before_units if keepu(u)])):
        problems.append('the migration changed a unit row it does not drop')
    # 2. No step and no unit row names 4830, and no row of leg 4 seq 37..53 is in the water.
    named = sorted(k for k, r in rows.items() if int(r['entry']) == BFD_SERRAKIS or
                   BFD_SERRAKIS in [int(e) for e in str(r['entries']).replace(' ', '').split(',') if e])
    if named:
        problems.append(f'steps still name {BFD_SERRAKIS}: {named}')
    orph = sorted((int(u['leg']), int(u['seq'])) for u in units if int(u['entry']) == BFD_SERRAKIS)
    if orph:
        problems.append(f'unit rows still name {BFD_SERRAKIS}: {orph}')
    flagged = sorted(k for k in rows if k[0] == 4 and 37 <= k[1] <= 53 and int(rows[k]['flags']) & BFD_SWIM_FLAG)
    if flagged:
        problems.append(f'leg 4 seq 37..53 rows in the water: {flagged}')
    # 3. Every row of leg 4 seq 36..53 is at least 22 yd (3D) from every 4827 spawn of the map.
    spawns = os.path.join(ROOT, 'data', 'plans', 'spawns-map48.tsv')
    if not os.path.exists(spawns):
        problems.append(f'{os.path.basename(spawns)} is missing: the distance to the Threshfins is unchecked')
    else:
        near = []
        for line in open(spawns, encoding='utf-8'):
            field = line.rstrip('\n').split('\t')
            if line.startswith('#') or len(field) < 5 or field[1] != str(BFD_THRESHFIN):
                continue
            near.append((field[0], (float(field[2]), float(field[3]), float(field[4]))))
        if not near:
            problems.append(f'{os.path.basename(spawns)} has no {BFD_THRESHFIN} spawn')
        for seq in range(36, 54):
            row = rows.get((4, seq))
            if row is None:
                problems.append(f'leg 4 seq {seq} is missing')
                continue
            close = [(math.dist(zf_xyz(row), xyz), guid) for guid, xyz in near if math.dist(zf_xyz(row), xyz) < BFD_SERRAKIS_MIN_YD]
            if close:
                problems.append(f'leg 4 seq {seq} stands {min(close)} from a {BFD_THRESHFIN} spawn (want {BFD_SERRAKIS_MIN_YD:.0f}+)')
    # 4. No 2D hop over 60 yd from leg 4 seq 36 to leg 5 seq 0, in plan order.
    order = sorted(rows)
    if (4, 36) in rows and (5, 0) in rows:
        first, last = order.index((4, 36)), order.index((5, 0))
        for i in range(first, last):
            a, b = zf_xyz(rows[order[i]]), zf_xyz(rows[order[i + 1]])
            hop = math.dist(a[:2], b[:2])
            if hop > BFD_SERRAKIS_MAX_HOP_YD:
                problems.append(f'{order[i]} -> {order[i + 1]} is a {hop:.1f} yd hop, over {BFD_SERRAKIS_MAX_HOP_YD:.0f}')
    # 5. The header counts equal the plan the migration makes: 7 legs, 381 steps, 145 pulls, 201 unit rows, 8 way-back rows.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) way-back rows', text)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            sum(1 for r in rows.values() if 'way back' in str(r['comment'])))
    if not counts:
        problems.append('the migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N way-back rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want != (7, 381, 145, 201, 8):
        problems.append(f'the plan is {want}, not (7, 381, 145, 201, 8)')
    # 6. A second run writes the same rows.
    again_rows, again_units = apply_migration(rows, units, text, 'blackfathom_deeps', source=os.path.basename(BFD_SERRAKIS_LEFT_FIX))
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    return problems


# bfd-full6-1615: the leg 4 wait rows stood on the dry point -716.8 -90.933, only 22.7 yd (3D) from the wandering Deep Pool
# Threshfin 20026314 (spawn -700.743 -77.355 -38.336, movetype 1). It reached them and kept step 274 paused for ~5 min ("a fight
# lasted more than 180 s and no engaged unit lost hp in 60 s, kept on by entry 4827 at 82 %") while nobody could hit it on the
# pool floor. The same point is used by seq 5, 36 and 37..51; the north ledge point the party walks in every run (seq 6, 35, 52)
# stands 43.6 yd from that spawn and 60+ yd from every other 4827, so the waiting rows go there.
BFD_LEDGE_WAIT_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_10_50_tortoisebots_plan_blackfathom_deeps_ledge_wait.sql')
BFD_LEDGE_WAIT_POINT = (-707.733, -35.200, -29.831)      # leg 4 seq 6, the north ledge point
BFD_LEDGE_WAIT_OLD = (-716.800, -90.933)                 # the dry point the waiting rows stood on (2D)
BFD_LEDGE_WAIT_ROWS = (0, 1) + tuple(range(36, 52))
BFD_LEDGE_WAIT_MIN_YD = 40.0                             # the nearest 4827 spawn (20026314) stands 43.6 yd from the ledge
BFD_LEDGE_WAIT_MAX_HOP_YD = 60.0
BFD_LEDGE_WAIT_COMMENT = 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'


def test_blackfathom_ledge_wait():
    """bfd-full6-1615: the leg 4 waiting rows stand on the north ledge, out of the wandering Threshfin's reach.

    The migration puts leg 4 seq 0, 1 and 36..51 on the north ledge point of seq 6 (moves, flags 0, the reason in the comment),
    changes nothing else, keeps leg 4 contiguous 0..53, leaves no leg 4 row on the old dry point but seq 5, every changed row at
    least 40 yd (3D) from every 4827 spawn, the walk of seq 34..53 with no hop over 60 yd, the counts of the plan it makes (381
    steps, 145 pulls, 201 unit rows, 8 way-back rows), and writes the same rows on a second run. The rows the file does not touch
    are not judged here: the leg keeps the earlier long hops it already has (seq 8 -> 9 and 15 -> 17)."""
    problems = []
    if not os.path.exists(BFD_LEDGE_WAIT_FIX):
        return [f'{os.path.basename(BFD_LEDGE_WAIT_FIX)} is missing: the waiting rows stand 22.7 yd from the wandering Threshfin']
    text = open(BFD_LEDGE_WAIT_FIX, encoding='utf-8').read()
    rows, units = final_plan('blackfathom_deeps', skip='spur_skip')
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('ledge_wait', 'spur_skip'))
    # The later stand_pulls file turns leg 4 seq 1 into the pull of group 1: the seq-1 assertion is judged on the plan without it.
    locked_rows, _locked_units = final_plan('blackfathom_deeps', skip=('stand_pulls', 'spur_skip'))
    # 1. The rows of leg 4 seq 0, 1 and 36..51, leg 4 contiguous 0..53, and nothing else changed.
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    for seq in BFD_LEDGE_WAIT_ROWS:
        row = locked_rows.get((4, seq)) if seq == 1 else rows.get((4, seq))
        if row is None:
            problems.append(f'leg 4 seq {seq} is missing')
            continue
        if row['kind'] != 'move' or zf_xyz(row) != BFD_LEDGE_WAIT_POINT or int(row['flags']):
            problems.append(f'leg 4 seq {seq} is {row["kind"]} {zf_xyz(row)} flags {row["flags"]}, '
                            f'not move {BFD_LEDGE_WAIT_POINT} flags 0')
        if int(row['entry']) or float(row['radius']) or int(row['item']) or int(row['param']) or int(row['timeout_s']) or row['entries']:
            problems.append(f'leg 4 seq {seq} carries an entry, radius, item, param, timeout or entries')
        if row['comment'] != BFD_LEDGE_WAIT_COMMENT:
            problems.append(f'leg 4 seq {seq} carries {row["comment"]!r}')
    changed = {(4, seq) for seq in BFD_LEDGE_WAIT_ROWS}
    keep = lambda k: k not in changed
    before = {k: v for k, v in before_rows.items() if keep(k)}
    after = {k: v for k, v in rows.items() if keep(k)}
    if before != after:
        other = sorted(set(before) ^ set(after)) or sorted(k for k in before if before[k] != after.get(k))
        problems.append(f'a row outside leg 4 seq 0, 1 and 36..51 changed: {other[:5]}')
    if sorted(map(str, units)) != sorted(map(str, before_units)):
        problems.append('the migration changed a unit row')
    # 2. Every changed row is at least 40 yd (3D) from every 4827 spawn of the map (the nearest stands 43.6 yd from the ledge).
    spawns, _paths = P.read_spawns(48)
    near = [(s['guid'], (s['x'], s['y'], s['z'])) for s in spawns if s['entry'] == BFD_THRESHFIN]
    if not near:
        problems.append('the spawn list of map 48 has no 4827 spawn')
    for seq in BFD_LEDGE_WAIT_ROWS:
        row = locked_rows.get((4, seq)) if seq == 1 else rows.get((4, seq))
        if row is None or not near:
            continue
        close = [(math.dist(zf_xyz(row), xyz), guid) for guid, xyz in near if math.dist(zf_xyz(row), xyz) < BFD_LEDGE_WAIT_MIN_YD]
        if close:
            problems.append(f'leg 4 seq {seq} stands {min(close)} from a {BFD_THRESHFIN} spawn (want {BFD_LEDGE_WAIT_MIN_YD:.0f}+)')
    # 3. No leg 4 row keeps the old dry point, except seq 5. The later pool_edge_move file walks seq 4 through that point
    # (it is the dry point the seq 3 pull leads to) and the later stand_pulls file makes seq 2 the dry point stand; this check
    # judges the plan without them.
    pre_pool_rows, _pre_pool_units = final_plan('blackfathom_deeps', skip=('pool_edge_move', 'stand_pulls', 'spur_skip'))
    old = sorted(k for k in pre_pool_rows if k[0] == 4 and abs(float(pre_pool_rows[k]['x']) - BFD_LEDGE_WAIT_OLD[0]) < 0.01
                 and abs(float(pre_pool_rows[k]['y']) - BFD_LEDGE_WAIT_OLD[1]) < 0.01)
    if old != [(4, 5)]:
        problems.append(f'leg 4 rows on the old dry point are {old}, not only (4, 5)')
    # 4. The walk of leg 4 seq 34..53 has no hop over 60 yd (the rows before it keep the hops this file does not touch).
    for a, b in zip(range(34, 53), range(35, 54)):
        ra, rb = rows.get((4, a)), rows.get((4, b))
        if ra is None or rb is None:
            problems.append(f'leg 4 seq {a} or {b} is missing')
            continue
        hop = math.dist(zf_xyz(ra), zf_xyz(rb))
        if hop > BFD_LEDGE_WAIT_MAX_HOP_YD:
            problems.append(f'leg 4 seq {a} -> {b} is a {hop:.1f} yd hop, over {BFD_LEDGE_WAIT_MAX_HOP_YD:.0f}')
    # 5. The header counts equal the plan the migration makes: 7 legs, 381 steps, 145 pulls, 201 unit rows, 8 way-back rows.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) way-back rows', text)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            sum(1 for r in rows.values() if 'way back' in str(r['comment'])))
    if not counts:
        problems.append('the migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N way-back rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want != (7, 381, 145, 201, 8):
        problems.append(f'the plan is {want}, not (7, 381, 145, 201, 8)')
    # 6. The migration writes only the waiting rows' moves, and a second run writes the same rows.
    seqs = set()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`(.*?);", text, re.S):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step' or not re.search(r"`leg` = 4\b", m.group(3)) \
                or not re.search(r"`kind` = 'move'", m.group(3)):
            problems.append(f'the migration does more than update leg 4 moves: {m.group(1)} {m.group(2)}')
            continue
        seq_m = re.search(r"`seq` = (\d+)", m.group(3))
        if seq_m:
            seqs.add(int(seq_m.group(1)))
        else:
            problems.append(f'the migration updates a leg 4 move with no seq: {m.group(0)[:80]}')
    if seqs != set(BFD_LEDGE_WAIT_ROWS):
        problems.append(f'the migration updates leg 4 seqs {sorted(seqs)}, not {list(BFD_LEDGE_WAIT_ROWS)}')
    again_rows, again_units = apply_migration(rows, units, text, 'blackfathom_deeps', source=os.path.basename(BFD_LEDGE_WAIT_FIX))
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    return problems


# bfd-full7-0015: leg 4 seq 4 (the walk after pull group 2) stood at -725.333 -106.667, 13.6 yd (3D) from the wandering Deep Pool
# Threshfin 20027400 (spawn -726.514 -118.253 -36.898, movetype 1). The party walked onto the pool edge over it and the step paused
# three times ("a fight lasted more than 180 s and no engaged unit lost hp in 60 s, kept on by entry 4827 at 96-100 %") while
# nobody could hit the fish on the pool floor. The dry point of seq 5 is 29.9 yd from that spawn, so the walk goes there.
BFD_POOL_EDGE_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_11_40_tortoisebots_plan_blackfathom_deeps_pool_edge_move.sql')
BFD_POOL_EDGE_POINT = (-716.800, -90.933, -29.831)        # leg 4 seq 5, the dry floor north of pull group 1
BFD_POOL_EDGE_OLD = (-725.333, -106.667)                  # leg 4 seq 4, the pool edge point (2D)
BFD_POOL_EDGE_FISH = '20027400'                           # the wandering 4827 spawn the old point stood over
BFD_POOL_EDGE_FISH_YD = 29.0                              # the dry point stands 29.9 yd from it
BFD_POOL_EDGE_MIN_YD = 22.0                               # the nearest 4827 spawn (20026314) stands 22.7 yd from the dry point
BFD_POOL_EDGE_WALK_MIN_YD = 20.0
BFD_POOL_EDGE_WALK_ROWS = range(2, 12)                    # the moves of the two pulls, the walk and the way on (seq 2, 3 pull)
BFD_POOL_EDGE_MAX_HOP_YD = 60.0
BFD_POOL_EDGE_COMMENT = 'off the pool edge: 29.9 yd from the wandering Threshfin 20027400 (the old point stood 13.6 yd over it; bfd-full7-0015)'


def test_blackfathom_pool_edge_move():
    """bfd-full7-0015: the walk after pull group 2 goes to the dry point, off the Threshfin pool edge.

    The migration puts leg 4 seq 4 (a move) on the dry point of seq 5 with flags 0, changes no other step or unit row, keeps
    leg 4 contiguous 0..53, keeps the row at least 29 yd (3D) from the wandering 20027400 and at least 22 yd (3D) from every
    4827 spawn, every move of seq 2..11 at least 20 yd (3D) from every 4827 spawn (the seq 2 and 3 pull stands are pulls and not
    judged), no hop into or out of it over 60 yd, carries the counts of the plan it makes (381 steps, 145 pulls, 201 unit rows,
    8 way-back rows), and writes the same rows on a second run."""
    problems = []
    if not os.path.exists(BFD_POOL_EDGE_FIX):
        return [f'{os.path.basename(BFD_POOL_EDGE_FIX)} is missing: the walk after pull group 2 crosses the Threshfin pool edge']
    text = open(BFD_POOL_EDGE_FIX, encoding='utf-8').read()
    rows, units = final_plan('blackfathom_deeps', skip='spur_skip')
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('pool_edge_move', 'spur_skip'))
    # 1. Leg 4 seq 4 is the move, leg 4 contiguous 0..53, and every other step and unit row is unchanged.
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    row = rows.get((4, 4))
    if row is None:
        problems.append('leg 4 seq 4 is missing')
    else:
        if row['kind'] != 'move' or zf_xyz(row) != BFD_POOL_EDGE_POINT or int(row['flags']):
            problems.append(f'leg 4 seq 4 is {row["kind"]} {zf_xyz(row)} flags {row["flags"]}, '
                            f'not move {BFD_POOL_EDGE_POINT} flags 0')
        if int(row['entry']) or float(row['radius']) or int(row['item']) or int(row['param']) or int(row['timeout_s']) or row['entries']:
            problems.append('leg 4 seq 4 carries an entry, radius, item, param, timeout or entries')
        if row['comment'] != BFD_POOL_EDGE_COMMENT:
            problems.append(f'leg 4 seq 4 carries {row["comment"]!r}')
    before = {k: v for k, v in before_rows.items() if k != (4, 4)}
    after = {k: v for k, v in rows.items() if k != (4, 4)}
    if before != after:
        other = sorted(set(before) ^ set(after)) or sorted(k for k in before if before[k] != after.get(k))
        problems.append(f'a step row outside leg 4 seq 4 changed: {other[:5]}')
    if sorted(map(str, units)) != sorted(map(str, before_units)):
        problems.append('the migration changed a unit row')
    # 2. Leg 4 seq 4 is at least 29 yd (3D) from the wandering 20027400 and 22 yd from every 4827 spawn of the map.
    spawns = os.path.join(ROOT, 'data', 'plans', 'spawns-map48.tsv')
    near = []
    if not os.path.exists(spawns):
        problems.append(f'{os.path.basename(spawns)} is missing: the distance to the Threshfins is unchecked')
    else:
        for line in open(spawns, encoding='utf-8'):
            field = line.rstrip('\n').split('\t')
            if line.startswith('#') or len(field) < 5 or field[1] != str(BFD_THRESHFIN):
                continue
            near.append((field[0], (float(field[2]), float(field[3]), float(field[4]))))
        if not near:
            problems.append(f'{os.path.basename(spawns)} has no {BFD_THRESHFIN} spawn')
    fish = [(guide, xyz) for guide, xyz in near if guide == BFD_POOL_EDGE_FISH]
    if not fish:
        problems.append(f'{os.path.basename(spawns)} has no {BFD_THRESHFIN} spawn {BFD_POOL_EDGE_FISH}')
    for guide, xyz in fish:
        if math.dist(BFD_POOL_EDGE_POINT, xyz) < BFD_POOL_EDGE_FISH_YD:
            problems.append(f'leg 4 seq 4 stands {math.dist(BFD_POOL_EDGE_POINT, xyz):.1f} yd from the {BFD_POOL_EDGE_FISH} spawn '
                            f'(want {BFD_POOL_EDGE_FISH_YD:.0f}+)')
    close = [(round(math.dist(BFD_POOL_EDGE_POINT, xyz), 1), guide) for guide, xyz in near
             if math.dist(BFD_POOL_EDGE_POINT, xyz) < BFD_POOL_EDGE_MIN_YD]
    if close:
        problems.append(f'leg 4 seq 4 stands {min(close)} from a {BFD_THRESHFIN} spawn (want {BFD_POOL_EDGE_MIN_YD:.0f}+)')
    # 3. No leg 4 move row of seq 2..11 stands within 20 yd (3D) of a 4827 spawn (seq 2 and 3 are pulls: not judged).
    for seq in BFD_POOL_EDGE_WALK_ROWS:
        walk = rows.get((4, seq))
        if walk is None or walk['kind'] != 'move' or not near:
            continue
        close = [(round(math.dist(zf_xyz(walk), xyz), 1), guide) for guide, xyz in near
                 if math.dist(zf_xyz(walk), xyz) < BFD_POOL_EDGE_WALK_MIN_YD]
        if close:
            problems.append(f'leg 4 seq {seq} stands {min(close)} from a {BFD_THRESHFIN} spawn '
                            f'(want {BFD_POOL_EDGE_WALK_MIN_YD:.0f}+)')
    # 4. The hops into and out of seq 4 are under 60 yd.
    for a, b in ((3, 4), (4, 5)):
        ra, rb = rows.get((4, a)), rows.get((4, b))
        if ra is None or rb is None:
            problems.append(f'leg 4 seq {a} or {b} is missing')
            continue
        hop = math.dist(zf_xyz(ra), zf_xyz(rb))
        if hop > BFD_POOL_EDGE_MAX_HOP_YD:
            problems.append(f'leg 4 seq {a} -> {b} is a {hop:.1f} yd hop, over {BFD_POOL_EDGE_MAX_HOP_YD:.0f}')
    # 5. The header counts equal the plan the migration makes: 7 legs, 381 steps, 145 pulls, 201 unit rows, 8 way-back rows.
    counts = re.search(r'-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, (\d+) way-back rows', text)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            sum(1 for r in rows.values() if 'way back' in str(r['comment'])))
    if not counts:
        problems.append('the migration has no `-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, N way-back rows` header')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want != (7, 381, 145, 201, 8):
        problems.append(f'the plan is {want}, not (7, 381, 145, 201, 8)')
    # 6. A second run writes the same rows.
    again_rows, again_units = apply_migration(rows, units, text, 'blackfathom_deeps', source=os.path.basename(BFD_POOL_EDGE_FIX))
    if again_rows != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    return problems


# bfd-full8-0401 (2026-12-11, level 26): step 276 (leg 4 seq 3 = pull group 2) was fought on the Deep Pool Threshfin 20027400's
# pool edge (the party 1.7 yd (2D) over its spawn -726.514 -118.253 -36.898) and the step paused on a 4827 nobody could reach on the
# pool floor; step 342 (leg 5 seq 15 = pull group 8) put tank and healer 14.9 yd from the wandering Elementalist 20027423 and 15.4
# yd from the next 4813, and both died. Both rows become stand pulls from a floor point the party already stands on.
# bfd-full8-0401 review (round 7): the dry point stood 13.2 and 10.6 yd from the living 4812 spawns 20026324/20027398 on the pool
# floor below, and the group 7 spot 24.0 yd from 20027423, so the two stand points moved: the causeway between the water packs is
# inside their 25 yd circles, and the closest point clear of both is 15.4 yd east of seq 1 on the shore.
BFD_STAND_PULLS_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_11_63_tortoisebots_plan_blackfathom_deeps_stand_pulls.sql')
BFD_STAND_POINTS_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_11_66_tortoisebots_plan_blackfathom_deeps_stand_points.sql')
BFD_STAND_PULL_FLAG = 8192                                   # ai::kPlanFlagStandPull
BFD_STAND_PULL_POINT = (-706.000, -103.000, -30.080)          # leg 4 seq 2: the shore east of the pool-edge row
BFD_STAND_PULL_FISH = 20027400                               # the wandering 4827 the group 2 pull was fought over
BFD_STAND_PULL_FISH_YD = 25.0                                # the shore point stands 25.6 yd (2D) and 26.5 yd (3D) from it
BFD_STAND_PULL_FISH_3D = 22.0                                # and 22 yd (3D) from every 4827 spawn (20026314: 27.5 yd)
BFD_STAND_PULL_OWN_YD = 31.0                                 # the stand is 30.4 yd (2D) from group 2's 4811 (36.2 from the 4810)
BFD_STAND_PULL_PACK_YD = 25.0                                # the two 4812 spawns are 26.4 and 29.0 yd (2D) from it
BFD_STAND_PULL_RING_POINT = (-838.000, -106.800, -25.790)    # leg 5 seq 14: 1.5 yd north of the group 7 spot
BFD_STAND_PULL_RING = 20027423                               # the wandering Elementalist the group 8 spot stood by
BFD_STAND_PULL_RING_YD = 25.0                                # the stand is 25.4 yd (2D) from it
BFD_STAND_PULL_RING_OWN_YD = 28.0                            # and 19.6 yd (2D) from group 8's 4813
BFD_STAND_PULL_LANE = 800274280                              # the 4813 lane inside the old group 8 spot
BFD_STAND_PULL_LANE_YD = 35.0                                # the stand is 41.0 yd from its nearest node
BFD_STAND_PULL_MAX_HOP_YD = 60.0
BFD_STAND_PULL_ROWS = {
    (4, 1): dict(kind='pull', x=-721.240, y=-105.550, z=-30.080, radius=7.0, param=0, flags=0, timeout_s=0, entries='4809',
                 comment='pull group 1'),
    (4, 2): dict(kind='move', x=-706.000, y=-103.000, z=-30.080, radius=0, param=0, flags=0, timeout_s=0, entries='',
                 comment='stand for pull group 2: the shore east of the pool edge, 25.6 yd from the wandering Threshfin 20027400 '
                         'and 26.4/29.0 yd from the two 4812 spawns (the causeway between the water packs is inside both 25 yd)'),
    (4, 3): dict(kind='pull', x=-739.070, y=-106.350, z=-30.030, radius=7.0, param=15, flags=BFD_STAND_PULL_FLAG,
                 timeout_s=0, entries='4811,4810',
                 comment='pull group 2: stand pull from the shore point (seq 2), the fight held off the Threshfin pool edge '
                         '(bfd-full8-0401 step 276)'),
    (5, 12): dict(kind='pull', x=-815.870, y=-103.770, z=-25.730, radius=8.0, param=0, flags=0, timeout_s=0, entries='4813,4814',
                  comment='pull group 6'),
    (5, 13): dict(kind='pull', x=-838.000, y=-108.300, z=-25.790, radius=7.0, param=0, flags=0, timeout_s=0, entries='4814',
                  comment='pull group 7'),
    (5, 14): dict(kind='move', x=-838.000, y=-106.800, z=-25.790, radius=0, param=0, flags=0, timeout_s=0, entries='',
                  comment='stand for pull group 8: 1.5 yd north of the group 7 spot, 25.4 yd from the wandering Elementalist '
                          '20027423 and 41 yd from the 4813 lane 800274280 (bfd-full8-0401 step 342: tank and healer died at the '
                          'group 8 spot)'),
    (5, 15): dict(kind='pull', x=-846.980, y=-124.270, z=-25.790, radius=7.0, param=25, flags=BFD_STAND_PULL_FLAG,
                  timeout_s=0, entries='4813',
                  comment='pull group 8: stand pull from the group 7 spot (seq 14), tank and healer held off the Kelris ring '
                          '(bfd-full8-0401 step 342)'),
}
BFD_STAND_PULL_UNITS = {                       # (leg, seq, idx): (entry, x, y, z, role, comment)
    (4, 1, 0): (4809, -721.244, -105.552, -30.078, 'pack', ''),
    (4, 3, 0): (4811, -736.063, -107.223, -30.059, 'pack', ''),
    (4, 3, 1): (4810, -742.068, -105.479, -30.007, 'pack', ''),
    (5, 12, 0): (4813, -813.087, -99.317, -25.670, 'pack', ''),
    (5, 12, 1): (4814, -818.654, -108.217, -25.787, 'pack', ''),
    (5, 13, 0): (4814, -837.999, -108.302, -25.787, 'pack', ''),
    (5, 15, 0): (4813, -846.982, -124.266, -25.787, 'pack', ''),
}


def test_blackfathom_stand_pulls():
    """bfd-full8-0401 steps 276 and 342: pull groups 2 and 8 pulled from a point the party reaches without waking a water pack.

    Leg 4 (pull group 1 one row earlier): seq 1 the plain pull, seq 2 the shore point 15.4 yd east of it as a move, seq 3 the
    stand pull of group 2 (flag 8192, param 15) held 25.6 yd (2D) from the wandering Threshfin 20027400 and 26.4/29.0 yd from the
    two living 4812 spawns. Leg 5 (groups 6 and 7 one row earlier): seq 12 and 13 plain pulls, seq 14 the group 7 spot moved 1.5 yd
    north as a move, seq 15 the stand pull of group 8 (flag 8192, param 25) held 25.4 yd (2D) from the wandering Elementalist
    20027423. Both stand rows pass plan_clearance's own stand rule (no living pack or lane inside 25 yd), asserted through the tool.
    Every other step and unit row is the plan without the files, leg 4 stays contiguous 0..53, leg 5 keeps its seqs, the counts are
    381 steps / 145 pulls / 201 unit rows, every hop of the two walks is under 60 yd, and a second run writes the same rows."""
    problems = []
    for path in (BFD_STAND_PULLS_FIX, BFD_STAND_POINTS_FIX):
        if not os.path.exists(path):
            return [f'{os.path.basename(path)} is missing: pull groups 2 and 8 are fought on the Threshfin pool edge '
                    f'and the Kelris ring']
    text = open(BFD_STAND_PULLS_FIX, encoding='utf-8').read()
    points_text = open(BFD_STAND_POINTS_FIX, encoding='utf-8').read()
    rows, units = final_plan('blackfathom_deeps', skip='spur_skip')
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('stand_pulls', 'stand_points', 'spur_skip'))
    # 1. The seven rows are the table's, and every other step and unit row is the plan without the two files.
    for key, want in BFD_STAND_PULL_ROWS.items():
        row = rows.get(key)
        if row is None:
            problems.append(f'leg {key[0]} seq {key[1]} is missing')
            continue
        for col, value in want.items():
            got = row[col]
            if isinstance(value, float):
                if abs(float(got) - value) > 0.001:
                    problems.append(f'leg {key[0]} seq {key[1]} reads {col} = {got!r}, not {value!r}')
            elif got != value:
                problems.append(f'leg {key[0]} seq {key[1]} reads {col} = {got!r}, not {value!r}')
        if int(row['entry']) or int(row['item']) or int(row['door']):
            problems.append(f'leg {key[0]} seq {key[1]} carries entry {row["entry"]}, item {row["item"]}, door {row["door"]}')
    for key in sorted(set(rows) | set(before_rows)):
        if key in BFD_STAND_PULL_ROWS:
            continue
        if rows.get(key) != before_rows.get(key):
            problems.append(f'leg {key[0]} seq {key[1]} changed although the migration writes leg 4 seq 1-3 and leg 5 seq 12-15')
    as_map = lambda us: {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in us}
    want_units = {k: u for k, u in as_map(before_units).items()
                  if k[:2] not in {(4, 1), (4, 2), (4, 3), (5, 12), (5, 13), (5, 14), (5, 15)}}
    want_units.update({k: dict(plan='blackfathom_deeps', leg=k[0], seq=k[1], idx=k[2], entry=v[0], x=v[1], y=v[2], z=v[3],
                               role=v[4], comment=v[5]) for k, v in BFD_STAND_PULL_UNITS.items()})
    got_units = as_map(units)
    for key in sorted(set(got_units) | set(want_units)):
        a, b = got_units.get(key), want_units.get(key)
        if a is None or b is None or any(str(a.get(c)) != str(b.get(c)) for c in
                                         ('entry', 'x', 'y', 'z', 'role', 'comment')):
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} reads {a}, not {b}')
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    if sorted(k[1] for k in rows if k[0] == 5) != sorted(k[1] for k in before_rows if k[0] == 5):
        problems.append('leg 5 lost or gained a seq')
    counts = re.search(r'^-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, '
                       r'(\d+) way-back rows', text, re.M)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            sum(1 for r in rows.values() if 'way back' in str(r['comment'])))
    if not counts:
        problems.append('the header line "-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, '
                        'N way-back rows" is missing')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want != (7, 381, 145, 201, 8):
        problems.append(f'the plan is {want}, not (7, 381, 145, 201, 8)')
    # 2. Both stands pass plan_clearance's own stand rule (25 yd, 2D, from every living pack and lane of the row bar the pull's
    #    own): the tool's finding is the contract, not a second list of spawns here.
    for key in ((4, 2), (5, 14)):
        for f in PC.clearance_findings(rows, units, 48, scope=PC.scope_rows((key[0], key[1], key[1]))):
            if f.what == 'stand':
                problems.append(f.text)
    # 3. The leg 4 stand: 25+ yd (2D) and 22+ yd (3D) from the 20027400 it held the fight over, 22+ yd (3D) from every 4827
    #    spawn of the map, 25+ yd from the two 4812 spawns it stood next to, and within 31 yd (2D) of group 2's own units.
    spawns, paths = P.read_spawns(48)
    fish = [(s['guid'], (s['x'], s['y'], s['z'])) for s in spawns if s['entry'] == BFD_THRESHFIN]
    if not fish:
        problems.append(f'spawns-map48.tsv has no {BFD_THRESHFIN} spawn')
    stand = BFD_STAND_PULL_POINT
    for guide, xyz in fish:
        if guide == BFD_STAND_PULL_FISH:
            flat, deep = math.hypot(stand[0] - xyz[0], stand[1] - xyz[1]), math.dist(stand, xyz)
            if flat < BFD_STAND_PULL_FISH_YD or deep < BFD_STAND_PULL_FISH_3D:
                problems.append(f'the leg 4 seq 2 stand is {flat:.1f} yd (2D) / {deep:.1f} yd (3D) from the '
                                f'{BFD_STAND_PULL_FISH} spawn')
        if math.dist(stand, xyz) < BFD_STAND_PULL_FISH_3D:
            problems.append(f'the leg 4 seq 2 stand is {math.dist(stand, xyz):.1f} yd (3D) from the {BFD_THRESHFIN} spawn {guide} '
                            f'(want {BFD_STAND_PULL_FISH_3D:.0f}+)')
    for s in spawns:
        if s['guid'] not in (20026324, 20027398):
            continue
        d = math.hypot(stand[0] - s['x'], stand[1] - s['y'])
        if d < BFD_STAND_PULL_PACK_YD:
            problems.append(f'the leg 4 seq 2 stand is {d:.1f} yd (2D) from the 4812 spawn {s["guid"]} '
                            f'(want {BFD_STAND_PULL_PACK_YD:.0f}+)')
    own = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (4, 3)]
    if len(own) != 2:
        problems.append(f'leg 4 seq 3 owns {len(own)} unit rows, not 2')
    flat = [math.hypot(stand[0] - p[0], stand[1] - p[1]) for p in own]
    if flat and min(flat) > BFD_STAND_PULL_OWN_YD:
        problems.append(f'the leg 4 seq 2 stand is {min(flat):.1f} yd (2D) from group 2\'s own units '
                        f'(want {BFD_STAND_PULL_OWN_YD:.0f} or less)')
    # 4. The leg 5 stand: within 28 yd (2D) of group 8's unit, 25+ yd (2D) from every 4813/4814 spawn a pull of leg 5 seq 16 or
    #    later owns, and 35+ yd from every node of the lane 800274280 the old spot stood on.
    ring = BFD_STAND_PULL_RING_POINT
    own = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (5, 15)]
    if len(own) != 1:
        problems.append(f'leg 5 seq 15 owns {len(own)} unit rows, not 1')
    flat = [math.hypot(ring[0] - p[0], ring[1] - p[1]) for p in own]
    if flat and min(flat) > BFD_STAND_PULL_RING_OWN_YD:
        problems.append(f'the leg 5 seq 14 stand is {min(flat):.1f} yd (2D) from group 8\'s unit '
                        f'(want {BFD_STAND_PULL_RING_OWN_YD:.0f} or less)')
    owner, _per_row = PC.owners_of(units, spawns, paths)
    ring_guids = set()
    for s in spawns:
        if s['entry'] not in (4813, 4814):
            continue
        o = owner.get(s['guid'])
        if o is None or o[0] != 5 or o[1] < 16 or rows[o]['kind'] != 'pull':
            continue
        ring_guids.add(s['guid'])
        d = math.hypot(ring[0] - s['x'], ring[1] - s['y'])
        if d < BFD_STAND_PULL_RING_YD:
            problems.append(f'the leg 5 seq 14 stand is {d:.1f} yd (2D) from the {s["entry"]} spawn {s["guid"]} of the leg 5 '
                            f'seq {o[1]} pull (want {BFD_STAND_PULL_RING_YD:.0f}+)')
    if BFD_STAND_PULL_RING not in ring_guids:
        problems.append(f'the check is blind: no leg 5 seq 16+ pull owns the {BFD_STAND_PULL_RING} spawn')
    nodes = paths.get(BFD_STAND_PULL_LANE)
    if not nodes:
        problems.append(f'paths-map48.tsv has no path {BFD_STAND_PULL_LANE}')
    for node in nodes:
        d = math.hypot(ring[0] - node[0], ring[1] - node[1])
        if d < BFD_STAND_PULL_LANE_YD:
            problems.append(f'the leg 5 seq 14 stand is {d:.1f} yd from a node of path {BFD_STAND_PULL_LANE} '
                            f'(want {BFD_STAND_PULL_LANE_YD:.0f}+)')
    # 5. Both stand pulls carry the flag with a move right before them; the earlier pulls are plain.
    for key in ((4, 3), (5, 15)):
        row = rows.get(key) or {}
        if int(row.get('flags', 0)) != BFD_STAND_PULL_FLAG:
            problems.append(f'leg {key[0]} seq {key[1]} does not carry flag {BFD_STAND_PULL_FLAG}')
        prev = rows.get((key[0], key[1] - 1)) or {}
        if prev.get('kind') != 'move':
            problems.append(f'leg {key[0]} seq {key[1] - 1} is {prev.get("kind")!r}, not the stand move before leg {key[0]} '
                            f'seq {key[1]}')
    for key in ((4, 1), (5, 12), (5, 13)):
        row = rows.get(key) or {}
        if row.get('kind') != 'pull' or int(row.get('flags', 0)) or int(row.get('param', 0)):
            problems.append(f'leg {key[0]} seq {key[1]} is not a plain pull: {row.get("kind")!r} flags {row.get("flags")} '
                            f'param {row.get("param")}')
    # 6. No hop of the two walks is over 60 yd, and the plan's move-to-move long hops (CountLongHops: a move more than 60 yd
    #    from the move before it, the loader's warning) grow by no more than the stand's 15.4 yd step east: the moves it counts
    #    are seq 0 (the north ledge) to seq 2, so that pair reads 67.8 yd where it read 56.5, though the party's own walk there
    #    is seq 0 -> seq 1 (a pull, 71.6 yd, not counted) and then seq 1 -> seq 2.
    moves = [zf_xyz(r) for k, r in sorted(rows.items()) if r['kind'] in ('move', 'move_direct')]
    before_moves = [zf_xyz(r) for k, r in sorted(before_rows.items()) if r['kind'] in ('move', 'move_direct')]
    long_hops = lambda pts: sum(1 for a, b in zip(pts, pts[1:]) if math.dist(a, b) > BFD_STAND_PULL_MAX_HOP_YD)
    if long_hops(moves) > long_hops(before_moves) + 1:
        problems.append(f'the plan counts {long_hops(moves)} move hops over {BFD_STAND_PULL_MAX_HOP_YD:.0f} yd, '
                        f'{long_hops(before_moves)} before the file')
    for leg, walk in ((4, range(1, 4)), (5, range(11, 16))):
        for a, b in zip(walk, list(walk)[1:]):
            ra, rb = rows.get((leg, a)), rows.get((leg, b))
            if ra is None or rb is None:
                problems.append(f'leg {leg} seq {a} or {b} is missing')
                continue
            hop = math.dist(zf_xyz(ra), zf_xyz(rb))
            if hop > BFD_STAND_PULL_MAX_HOP_YD:
                problems.append(f'leg {leg} seq {a} -> {b} is a {hop:.1f} yd hop, over {BFD_STAND_PULL_MAX_HOP_YD:.0f}')
    # 7. The two files in name order write the rows above, and a second run of either writes nothing new (each on the plan state
    #    before it, as the updater applies them once).
    mid_rows, mid_units = apply_migration(before_rows, before_units, text, 'blackfathom_deeps',
                                          source=os.path.basename(BFD_STAND_PULLS_FIX))
    again_rows, again_units = apply_migration(mid_rows, mid_units, text, 'blackfathom_deeps',
                                              source=os.path.basename(BFD_STAND_PULLS_FIX))
    if again_rows != mid_rows or sorted(map(str, again_units)) != sorted(map(str, mid_units)):
        problems.append(f'{os.path.basename(BFD_STAND_PULLS_FIX)} is not idempotent: a second run writes other rows')
    final_rows, final_units = apply_migration(mid_rows, mid_units, points_text, 'blackfathom_deeps',
                                              source=os.path.basename(BFD_STAND_POINTS_FIX))
    if final_rows != rows or sorted(map(str, final_units)) != sorted(map(str, units)):
        problems.append(f'{os.path.basename(BFD_STAND_POINTS_FIX)} on {os.path.basename(BFD_STAND_PULLS_FIX)} does not '
                        f'write the rows above')
    again_rows, again_units = apply_migration(final_rows, final_units, points_text, 'blackfathom_deeps',
                                              source=os.path.basename(BFD_STAND_POINTS_FIX))
    if again_rows != final_rows or sorted(map(str, again_units)) != sorted(map(str, final_units)):
        problems.append(f'{os.path.basename(BFD_STAND_POINTS_FIX)} is not idempotent: a second run writes other rows')
    return problems


# bfd-full9-1646 (2026-12-11, level 26): step 277 (leg 4 seq 4) paused "unreachable: the lead bot's way to that point crosses or
# ends in liquid". The group 2 fight had dragged tank and three dps into the Deep Pool Threshfin's pool, and the swim rule's 80 yd
# wet-stretch cap (TbRunLiquid.h kSwimMaxLineYd) was hit on the pool floor, not a liquid type or a missing swim flag. The spur has
# paused every run since full6, always on a Threshfin; no dry point near group 2 is 25 yd from both 4812 spawns and 20027400, so
# the two pulls and the three moves between them become plain moves on the north ledge the party already stands on (seq 0 and
# seq 6), and the three spur packs stay alive: no later row of the plan comes near them.
BFD_SPUR_SKIP_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_11_73_tortoisebots_plan_blackfathom_deeps_spur_skip.sql')
BFD_SPUR_LEDGE = (-707.733, -35.200, -29.831)   # leg 4 seq 0 and seq 6: the north ledge point the leg 4 spur rows move to
BFD_SPUR_SEQS = (1, 2, 3, 4, 5)
BFD_SPUR_UNITS = (20027396, 20027397, 20027399)  # the spur spawns: 4811/4809/4810 left alive for the whole plan
BFD_SPUR_YD = 25.0                              # no row of legs 4..6 after leg 4 seq 0 stands this close (2D) to a spur spawn


def test_blackfathom_spur_skip():
    """bfd-full9-1646 step 277: leg 4's Threshfin-pool spur (pull groups 1 and 2) is left alone.

    Leg 4 seq 1..5 are plain moves on the north ledge point of seq 0 and seq 6 (flags 0, no entry, entries, radius or param), the
    unit rows of seq 1 and seq 3 are gone, leg 4 stays contiguous 0..53, and no other step or unit row changes. plan_clearance's
    own findings lose every error of leg 4 seq 1, 3 and 6, keep no error on leg 4 seq 1..6 and gain no finding anywhere (compared
    by (leg, seq, kind, ident)). The three spur spawns 20027396/20027397/20027399 are owned by no row and no row of legs 4..6 after
    leg 4 seq 0 stands within 25 yd (2D) of them. The header counts are 7 legs / 381 steps / 143 pulls / 198 unit rows / 8 way-back
    rows, and a second run writes the same rows."""
    problems = []
    if not os.path.exists(BFD_SPUR_SKIP_FIX):
        return [f'{os.path.basename(BFD_SPUR_SKIP_FIX)} is missing: the leg 4 Threshfin-pool spur is still pulled']
    text = open(BFD_SPUR_SKIP_FIX, encoding='utf-8').read()
    rows, units = final_plan('blackfathom_deeps')
    before_rows, before_units = final_plan('blackfathom_deeps', skip='spur_skip')
    # 1. Leg 4 seq 1..5 are the ledge moves, leg 4 stays contiguous 0..53, and every other step and unit row is unchanged.
    for seq in BFD_SPUR_SEQS:
        row = rows.get((4, seq))
        if row is None:
            problems.append(f'leg 4 seq {seq} is missing')
            continue
        if row['kind'] != 'move':
            problems.append(f'leg 4 seq {seq} is {row["kind"]!r}, not a move')
        if any(abs(float(row[c]) - v) > 0.001 for c, v in zip(('x', 'y', 'z'), BFD_SPUR_LEDGE)):
            problems.append(f'leg 4 seq {seq} stands at {zf_xyz(row)}, not {BFD_SPUR_LEDGE}')
        if (int(row['flags']) or int(row['entry']) or str(row['entries']) or float(row['radius']) or int(row['param'])
                or int(row['timeout_s']) or int(row['item']) or int(row['door'])):
            problems.append(f'leg 4 seq {seq} carries flags {row["flags"]}, entry {row["entry"]}, entries {row["entries"]!r}, '
                            f'radius {row["radius"]}, param {row["param"]}, timeout {row["timeout_s"]}')
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    touched = {(4, seq) for seq in BFD_SPUR_SEQS}
    for key in sorted(set(rows) | set(before_rows)):
        if key in touched:
            continue
        if rows.get(key) != before_rows.get(key):
            problems.append(f'leg {key[0]} seq {key[1]} changed although the migration writes leg 4 seq 1..5')
    as_map = lambda us: {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in us}
    got_units, was_units = as_map(units), as_map(before_units)
    for key in sorted(set(got_units) | set(was_units)):
        if key[0] == 4 and key[1] in (1, 3):
            if key in got_units:
                problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} is still owned although the spur is left alone')
            continue
        if got_units.get(key) != was_units.get(key):
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} reads {got_units.get(key)}, '
                            f'not {was_units.get(key)}')
    # 2. plan_clearance's findings, before and after the file: no new finding anywhere, no error left on leg 4 seq 1..6, and the
    #    before-plan's own errors on leg 4 seq 1, 3 and 6 are gone.
    findings = PC.clearance_findings(rows, units, 48)
    was_findings = PC.clearance_findings(before_rows, before_units, 48)
    fkey = lambda f: (f.leg, f.seq, f.kind, f.ident)
    was_keys = {fkey(f) for f in was_findings}
    for f in findings:
        if fkey(f) not in was_keys:
            problems.append(f'the plan gained a finding: {f.level} {f.text}')
    for f in findings:
        if f.leg == 4 and 1 <= f.seq <= 6 and f.level == 'error':
            problems.append(f'leg 4 seq {f.seq} keeps an error: {f.text}')
    for seq in (1, 3, 6):
        if not any(f.leg == 4 and f.seq == seq and f.level == 'error' for f in was_findings):
            problems.append(f'the check is blind: the plan before the file has no error on leg 4 seq {seq}')
        if any(f.leg == 4 and f.seq == seq and f.level == 'error' for f in findings):
            problems.append(f'the errors of leg 4 seq {seq} are not gone')
    # 3. The three spur spawns are alive for the whole plan and no row of legs 4..6 after leg 4 seq 0 stands within 25 yd (2D).
    spawns, paths = P.read_spawns(48)
    owner, _per_row = PC.owners_of(units, spawns, paths)
    by_guid = {s['guid']: s for s in spawns}
    for guid in BFD_SPUR_UNITS:
        s = by_guid.get(guid)
        if s is None:
            problems.append(f'spawns-map48.tsv has no spawn {guid}')
            continue
        if guid in owner:
            problems.append(f'the {s["entry"]} spawn {guid} is pulled by leg {owner[guid][0]} seq {owner[guid][1]}')
    for key in sorted(rows):
        if key[0] not in (4, 5, 6) or key == (4, 0):
            continue
        row = rows[key]
        for guid in BFD_SPUR_UNITS:
            s = by_guid.get(guid)
            if s is None:
                continue
            d = math.hypot(float(row['x']) - s['x'], float(row['y']) - s['y'])
            if d < BFD_SPUR_YD:
                problems.append(f'leg {key[0]} seq {key[1]} stands {d:.1f} yd (2D) from the spur spawn {guid} '
                                f'(want {BFD_SPUR_YD:.0f}+)')
    # 4. The header counts equal the plan: 7 legs, 381 steps, 143 pulls, 198 unit rows, 8 way-back rows.
    counts = re.search(r'^-- blackfathom_deeps: map 48, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows, '
                       r'(\d+) way-back rows', text, re.M)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units),
            sum(1 for r in rows.values() if 'way back' in str(r['comment'])))
    if not counts:
        problems.append('the header line "-- blackfathom_deeps: map 48, N legs, N steps, N pull groups, N unit rows, '
                        'N way-back rows" is missing')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    if want != (7, 381, 143, 198, 8):
        problems.append(f'the plan is {want}, not (7, 381, 143, 198, 8)')
    # 5. The file on the before plan writes the rows above, and a second run writes nothing new.
    fixed_rows, fixed_units = apply_migration(before_rows, before_units, text, 'blackfathom_deeps',
                                              source=os.path.basename(BFD_SPUR_SKIP_FIX))
    if fixed_rows != rows or as_map(fixed_units) != got_units:
        problems.append(f'{os.path.basename(BFD_SPUR_SKIP_FIX)} does not write the rows above')
    again_rows, again_units = apply_migration(fixed_rows, fixed_units, text, 'blackfathom_deeps',
                                              source=os.path.basename(BFD_SPUR_SKIP_FIX))
    if again_rows != fixed_rows or as_map(again_units) != as_map(fixed_units):
        problems.append(f'{os.path.basename(BFD_SPUR_SKIP_FIX)} is not idempotent: a second run writes other rows')
    return problems


# TBF #1037: uldaman leg 7, the pull of group 4 (7290) beside Galgann's group.
ULD_PLAN = os.path.join(ROOT, 'sql', 'world', '2026_12_04_00_tortoisebots_plan_uldaman.sql')
ULD_GALGANN = os.path.join(ROOT, 'sql', 'world', '2026_12_09_01_tortoisebots_plan_uldaman_galgann_stand.sql')
ULD_STAND_PULL = 8192                                         # ai::kPlanFlagStandPull
# TBF #1163: uldaman leg 13, the Archaedas event's hold spot.
ULD_ARCHAEDAS = os.path.join(ROOT, 'sql', 'world', '2026_12_10_00_tortoisebots_uldaman_archaedas.sql')
ULD_ARCHAEDAS_HOLD = (13, 4)
ULD_ARCHAEDAS_SPOT = (102.0, 271.0, -51.7)
ULD_ARCHAEDAS_ENTRIES = '2748,7309,7077,7076,10120'
# uldaman leg 9, the Keeper's-door pack as two stand pulls, with the three Stonevault elites the plan never listed.
ULD_KEEPERS = os.path.join(ROOT, 'sql', 'world', '2026_12_10_17_tortoisebots_plan_uldaman_keepers_door_split.sql')
ULD_KEEPERS_HAND = {(9, s) for s in range(9, 15)}      # the rows the migration writes (the old seq 10-12 and two more)
ULD_KEEPERS_OLD_PULL = (13.0, 243.27)                  # the shipped step 113 pull point the wiped run used
ULD_OWN_TOL_YD = 0.6                                   # a unit row owns the spawn it stands on this close
ULD_KEEPERS_ROWS = {
    (9, 9): {'kind': 'move', 'x': 13.125, 'y': 268.000, 'z': -35.784, 'comment': 'pull group 4a stand'},
    (9, 10): {'kind': 'pull', 'x': 13.016, 'y': 243.259, 'z': -33.595, 'radius': 7.000, 'entries': '7320,7321', 'param': 30,
              'flags': ULD_STAND_PULL, 'comment': 'pull group 4a (north three); stand pull from seq 9'},
    (9, 11): {'kind': 'move', 'x': 13.000, 'y': 247.500, 'z': -34.400, 'comment': 'pull group 4b stand'},
    (9, 12): {'kind': 'pull', 'x': 21.305, 'y': 221.531, 'z': -31.372, 'radius': 13.000, 'entries': '7320,7321', 'param': 30,
              'flags': ULD_STAND_PULL, 'comment': 'pull group 4b (south five, three of them unlisted before); stand pull from seq 11'},
}
ULD_KEEPERS_UNITS = {
    (9, 10, 0): (7321, 16.013, 241.900, -32.902),
    (9, 10, 1): (7320, 16.340, 245.154, -33.768),
    (9, 10, 2): (7321, 6.695, 242.724, -34.116),
    (9, 12, 0): (7320, 9.201, 224.056, -31.864),
    (9, 12, 1): (7321, 27.678, 226.454, -31.787),
    (9, 12, 2): (7320, 28.386, 220.067, -31.442),
    (9, 12, 3): (7321, 19.955, 215.548, -30.396),
    (9, 12, 4): (7320, 25.083, 214.221, -30.539),
}


def uld_same_row(a, b):
    """True when two step rows hold the same values; `seq` (the row's place) and numbers written as int or float are compared
    by value."""
    if not a or not b:
        return False
    for col in set(a) | set(b):
        if col == 'seq':
            continue
        av, bv = a.get(col), b.get(col)
        if isinstance(av, (int, float)) and isinstance(bv, (int, float)):
            if abs(float(av) - float(bv)) > 0.001:
                return False
        elif av != bv:
            return False
    return True


def uldaman_galgann_apply(rows, text):
    """The step rows {(leg, seq): row} after the migration's statements (run in SQLite on the plan's step rows)."""
    db = sqlite3.connect(':memory:')
    db.execute('CREATE TABLE ai_dungeon_step (plan TEXT, leg INT, seq INT, kind TEXT, entry INT, x REAL, y REAL, z REAL, '
               'radius REAL, item INT, param INT, flags INT, timeout_s INT, entries TEXT, comment TEXT)')
    cols = ('plan', 'leg', 'seq', 'kind', 'entry', 'x', 'y', 'z', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'comment')
    for r in rows.values():
        db.execute('INSERT INTO ai_dungeon_step VALUES (' + ','.join('?' * len(cols)) + ')', [r[c] for c in cols])
    for stmt in re.findall(r'\bUPDATE\s+`ai_dungeon_step`.*?;', text, re.S):
        db.execute(stmt.replace('`', ''))
    db.row_factory = sqlite3.Row
    return {(r['leg'], r['seq']): dict(r) for r in db.execute('SELECT * FROM ai_dungeon_step')}


def test_uldaman_galgann_stand_pull():
    """TBF #1037 (dev run 12-07: the pull of group 4, run step 82, wiped the party; Galgann 7291 and the Geologists 7030 joined).

    The migration is two UPDATEs of leg 7 seq 7 and 8 of the uldaman steps (no plan, leg or unit row, no step added), idempotent.
    Group 4 is a stand pull from the stand row right before it; the stand is on the plan's own row-9 point, within a ranged
    pull's reach (33 yd) of the pack's nearest unit and 25+ yd from every spawn that is alive then and not the pull's own (the
    Geologists, Galgann, the 4848/4849 patrol). plan_clearance (#1004, when it is in this tree) is clean on leg 7 seq 6-9."""
    problems = []
    if not os.path.exists(ULD_GALGANN):
        return [f'{os.path.basename(ULD_GALGANN)} is missing']
    text = open(ULD_GALGANN, encoding='utf-8').read()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`(.*?);", text, re.S):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step' or not re.search(r"`leg` = 7\b", m.group(3)):
            problems.append(f'the migration does more than update leg 7 steps: {m.group(1)} {m.group(2)}')
    table = read_plan(ULD_PLAN)
    base = {(int(s['leg']), int(s['seq'])): dict(s) for s in table['ai_dungeon_step'][1]}
    units = table['ai_dungeon_step_unit'][1]
    rows = uldaman_galgann_apply(base, text)
    if uldaman_galgann_apply(rows, text) != rows:
        problems.append('the migration is not idempotent: a second run writes other rows')
    changed = sorted(k for k in rows if rows[k] != base[k])
    if changed != [(7, 7), (7, 8)]:
        problems.append(f'rows changed other than leg 7 seq 7 and 8: {changed}')
    stand, pull = rows[(7, 7)], rows[(7, 8)]
    if stand['kind'] != 'move' or pull['kind'] != 'pull' or str(pull['entries']) != '7290':
        problems.append('leg 7 seq 7 / 8 are not the stand move and the pull of 7290')
    if not int(pull['flags']) & ULD_STAND_PULL:
        problems.append('leg 7 seq 8 is not a stand pull (8192)')
    if (float(stand['x']), float(stand['y']), float(stand['z'])) != (float(base[(7, 9)]['x']), float(base[(7, 9)]['y']), float(base[(7, 9)]['z'])):
        problems.append('the stand is not the plan\'s own leg 7 seq 9 point (a point the runs already walked)')
    own = [(float(u['x']), float(u['y'])) for u in units if (int(u['leg']), int(u['seq'])) == (7, 8)]
    sx, sy, sz = float(stand['x']), float(stand['y']), float(stand['z'])
    if not own or min(math.hypot(x - sx, y - sy) for x, y in own) > 33.0:
        problems.append('the stand is over 33 yd from the pack\'s nearest unit (a ranged pull reaches about 33)')
    dead = {(int(u['leg']), int(u['seq'])) for u in units if (int(u['leg']), int(u['seq'])) < (7, 8)}
    dead_xy = {(round(float(u['x']), 2), round(float(u['y']), 2)) for u in units if (int(u['leg']), int(u['seq'])) in dead}
    own_xy = {(round(x, 2), round(y, 2)) for x, y in own}
    spawns, _ = P.read_spawns(70)
    for sp in spawns:
        xy = (round(sp['x'], 2), round(sp['y'], 2))
        if sp['guid'] >= 25000000 or xy in own_xy or xy in dead_xy or abs(sp['z'] - sz) > 8.0:
            continue
        d = math.hypot(sp['x'] - sx, sp['y'] - sy)
        if d < 25.0 and sp['entry'] not in (7290,):
            problems.append(f"the stand is {d:.1f} yd from the living {sp['entry']} {sp['guid']} (want 25+)")
    for u in units:
        if (int(u['leg']), int(u['seq'])) == (7, 13) and int(u['entry']) in (7291, 7030):
            if math.hypot(float(u['x']) - sx, float(u['y']) - sy) < 40.0:
                problems.append(f"the stand is under 40 yd from Galgann's group ({u['entry']})")
    try:
        import plan_clearance as pcl
    except ImportError:
        pcl = None                                            # lands with #1026; the checks above hold until then
    if pcl is not None:
        steps = {k: dict(v) for k, v in rows.items()}
        errors = pcl.clearance_errors(steps, units, 70, scope=pcl.scope_rows((7, 6, 9)))
        problems.extend(f'plan_clearance: {e}' for e in errors)
    return problems


def test_uldaman_archaedas_hold_spot():
    """TBF #1163 (live run uld-60-1601: two of three event attempts wiped at the same step).

    The event's hold spot (leg 13 seq 4) was (94.0 267.8): 6.4 yd from a Guardian statue, 31-34 yd from the two Vault
    Warders, and the stand set's tether walked the tank back to the seats, where the warders killed the casters. The
    migration moves it to (102.0 271.0) beside Archaedas's own spawn: 15 yd from the nearest Guardian, equally far from
    both warders and 2.7 yd from the stand set's anchor. One UPDATE, idempotent; the row keeps its kind, entry, radius,
    param, flags, timeout and entries, and the plan keeps its 137 steps and 61 pulls."""
    problems = []
    if not os.path.exists(ULD_ARCHAEDAS):
        return [f'{os.path.basename(ULD_ARCHAEDAS)} is missing']
    text = open(ULD_ARCHAEDAS, encoding='utf-8').read()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`(.*?);", text, re.S):
        if m.group(2) != 'ai_dungeon_step':
            continue
        where = re.search(r"WHERE `plan` = 'uldaman' AND `leg` = 13 AND `seq` = 4 AND `kind` = 'hold'", m.group(3))
        if m.group(1) != 'UPDATE' or not where:
            problems.append(f'the migration writes a step row other than the leg 13 seq 4 hold: {m.group(1)} {m.group(2)}')
        else:
            set_cols = dict(re.findall(r"`(\w+)` = ([-\d.]+)", m.group(3)[:where.start()]))
            if sorted(set_cols) != ['x', 'y', 'z']:
                problems.append(f'the hold spot sets {sorted(set_cols)}, not x, y and z')
            for col, want in (('x', ULD_ARCHAEDAS_SPOT[0]), ('y', ULD_ARCHAEDAS_SPOT[1]), ('z', ULD_ARCHAEDAS_SPOT[2])):
                if col in set_cols and abs(float(set_cols[col]) - want) > 0.001:
                    problems.append(f'the hold spot sets {col} = {set_cols[col]}, not {want}')
    table = read_plan(ULD_PLAN)
    base = {(int(s['leg']), int(s['seq'])): dict(s) for s in table['ai_dungeon_step'][1]}
    if ULD_ARCHAEDAS_HOLD not in base:
        return problems + ['the shipped uldaman plan has no leg 13 seq 4 row']
    rows = uldaman_galgann_apply(base, text)
    if uldaman_galgann_apply(rows, text) != rows:
        problems.append('the migration is not idempotent: a second run writes other rows')
    changed = sorted(k for k in rows if rows[k] != base[k])
    if changed != [ULD_ARCHAEDAS_HOLD]:
        problems.append(f'rows changed other than leg 13 seq 4: {changed}')
    hold, was = rows.get(ULD_ARCHAEDAS_HOLD, {}), base[ULD_ARCHAEDAS_HOLD]
    for col, want in (('kind', 'hold'), ('entry', 2), ('radius', 45.0), ('param', 3), ('flags', 40),
                      ('timeout_s', 600), ('entries', ULD_ARCHAEDAS_ENTRIES)):
        if hold.get(col) != want:
            problems.append(f'the hold row reads {col} = {hold.get(col)!r}, not {want!r}')
    spot = (float(hold.get('x', 0.0)), float(hold.get('y', 0.0)), float(hold.get('z', 0.0)))
    spawns, _paths = P.read_spawns(70)
    guardians = [s for s in spawns if s['entry'] == 7076]
    warders = [s for s in spawns if s['entry'] == 10120
               and math.hypot(s['x'] - 104.34, s['y'] - 272.31) <= 35.0]
    boss = [s for s in spawns if s['entry'] == 2748]
    if not guardians or not boss or len(warders) != 2:
        return problems + ['the map 70 spawn list lost the Guardians, a Vault Warder or Archaedas']
    if min(math.hypot(s['x'] - spot[0], s['y'] - spot[1]) for s in boss) > 3.0:
        problems.append(f'the hold spot {spot} is not within 3 yd of Archaedas\'s spawn')
    if min(math.hypot(s['x'] - spot[0], s['y'] - spot[1]) for s in guardians) < 12.0:
        problems.append(f'the hold spot {spot} is under 12 yd from a Guardian statue')
    # the shiped point is the one the live run used: on a Guardian statue and 30+ yd from a warder
    old = (float(was['x']), float(was['y']))
    if min(math.hypot(s['x'] - old[0], s['y'] - old[1]) for s in guardians) >= 7.0:
        problems.append(f'the shipped hold spot {old} is not on a Guardian statue: the migration moves the wrong row')
    if min(math.hypot(s['x'] - old[0], s['y'] - old[1]) for s in warders) < 30.0:
        problems.append(f'the shipped hold spot {old} was not 30+ yd from a Vault Warder')
    if len(rows) != 137:
        problems.append(f'the plan has {len(rows)} steps, not 137')
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    if pulls != 61:
        problems.append(f'the plan has {pulls} pull steps, not 61')
    return problems
# ---- Maraudon (purple), TBF #1043: the first pass's approach packs pulled west to east from stands

MP_BASE = '2026_11_23_18_tortoisebots_plan_maraudon_purple.sql'
MP_STANDS = '2026_12_09_05_tortoisebots_plan_maraudon_purple_approach_stands.sql'
MP_LIVE139 = '2026_12_10_02_tortoisebots_plan_maraudon_purple_live139.sql'
MP_LANE_PATROLS = '2026_12_10_60_tortoisebots_plan_maraudon_purple_lane_patrols.sql'
MP_RESTS_AMBUSH = '2026_12_11_61_tortoisebots_plan_maraudon_purple_rests_ambush_stand.sql'
MP_PINS = os.path.join(ROOT, 'data', 'plans', 'maraudon_purple-clearance-pins.tsv')
MP_MESH = os.path.join(ROOT, 'data', 'maraudon-purple-mesh-points.tsv')
MP_STAND_FLAG = 8192
MP_REST_FLAG = 1048576
MP_WAKE_YD = 22.0          # a level-48 creature's wake range (20 yd + the levels above it)
MP_SHOT_YD = 36.0          # a stand within this of a unit of its pack is in the tank's shot (orange's stands are 24-35)
MP_JOIN_YD = 16.5
MP_ROUND2_MIN_ROWS = 40     # the stands, rests, moves, pulls and merged pull rows added past the first block
MP_LEG0_ERR_BASELINE = 220  # plan_clearance errors left in leg 0 (no pins): the unmapped draft route after seq 206
MP_LARVA_PATH = '800541270'  # the Spewed Larva 13533's waypoint path at the old detour's corner
MP_LARVA_ENTRY = 13533
MP_LARVA_CLEAR_YD = 30.0
MP_LARVA_LOOP = 'the plan walks into the Spewed Larva loop (13533 respawns 4 s after each kill)'
# The pulls of the block, west to east: (name, unit spawns (entry, x, y), a stand pull?, the stand point).
MP_PACKS = [
    ('group 43 Deeprot', [(13142, 688.886, -164.706)], False, None),
    ('group 42 Deeprot', [(13141, 669.350, -152.991)], False, None),
    ('pack 53 Deeprots', [(13141, 633.690, -167.711), (13142, 642.862, -160.182)], False, None),
    ('group 55 sludges', [(12222, 619.280, -131.684), (12222, 624.471, -126.815)], False, None),
    ('group 54 tricksters', [(11791, 597.286, -159.130), (11791, 597.202, -145.592)], False, None),
    ('patrol 12223 + 12237', [(12223, 756.757, -82.444), (12237, 756.757, -82.444)], True, (636.000, -113.600)),
    ('group 56 lurker', [(12223, 617.374, -99.958)], True, (636.000, -113.600)),
    ('west sludges', [(12222, 676.169, -110.746), (12222, 669.841, -110.025), (12222, 664.059, -109.324)], True, (640.000, -110.667)),
    ('group 40 lurker', [(12223, 699.160, -89.086)], True, (680.000, -107.830)),
    ('tricksters', [(12216, 736.766, -114.996), (11791, 739.910, -122.194), (11791, 742.923, -127.961), (12216, 747.838, -121.340),
                    (12217, 750.224, -129.533)], False, None),
    ('north lurker 20054645', [(12223, 740.259, -82.077)], True, (718.667, -105.333)),
    ('lurker 20054641', [(12223, 765.097, -112.538)], True, (737.000, -106.500)),
    ('four sludges', [(12222, 778.732, -145.498), (12222, 783.546, -140.058), (12222, 777.343, -136.791), (12222, 771.625, -140.803)],
     True, (746.667, -128.000)),
]
# The old return-pass rows (seq 337, 339-342, 343, 344, 378, 379, 380, 381 of the 2026_11_23_18 file) whose packs the block pulls first.
MP_DROPPED_OLD = (337, 339, 340, 341, 342, 343, 344, 378, 379, 380, 381)


def _replay_plan(files, plan):
    """The step and unit rows of `plan` after the given migrations in order: ({(leg, seq): step}, [unit], legs)."""
    scols = ['plan', 'leg', 'seq', 'kind', 'entry', 'x', 'y', 'z', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'comment']
    ucols = ['plan', 'leg', 'seq', 'idx', 'entry', 'x', 'y', 'z', 'role', 'comment']
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_plan (plan TEXT, map INTEGER, cc_priority TEXT, cc_always TEXT, kill_first TEXT,'
                         ' source TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_leg (plan TEXT, leg INTEGER, name TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_step (' + ', '.join(scols) + ');'
                         'CREATE TABLE ai_dungeon_step_unit (' + ', '.join(ucols) + ');')
        for path in files:
            sql = open(path, encoding='utf-8').read().replace('START TRANSACTION;', 'BEGIN;')
            sql = re.sub(r"(DELETE FROM|INSERT INTO) `ai_dungeon_boss`.*?;\n", '', sql, flags=re.S)
            db.executescript(sql)
        steps = {}
        for r in db.execute("SELECT %s FROM ai_dungeon_step WHERE plan = ?" % ','.join(scols), (plan,)):
            s = dict(zip(scols, r))
            steps[(int(s['leg']), int(s['seq']))] = s
        units = [dict(zip(ucols, r)) for r in db.execute("SELECT %s FROM ai_dungeon_step_unit WHERE plan = ? ORDER BY leg, seq, idx"
                                                         % ','.join(ucols), (plan,))]
        legs = db.execute("SELECT COUNT(*) FROM ai_dungeon_leg WHERE plan = ?", (plan,)).fetchone()[0]
    return steps, units, legs


def _mp_xyz(r):
    return float(r['x']), float(r['y']), float(r['z'])


def _mp_clearance_inputs(steps, units):
    st = {k: dict(kind=s['kind'], x=float(s['x']), y=float(s['y']), z=float(s['z']), flags=int(s['flags'])) for k, s in steps.items()}
    un = [dict(leg=int(u['leg']), seq=int(u['seq']), idx=int(u['idx']), entry=int(u['entry']), x=float(u['x']), y=float(u['y']),
               z=float(u['z'])) for u in units]
    return st, un


def test_maraudon_purple_approach_stands(mig=None, pins_path=None, mesh_path=None, base_only=False):
    """TBF #1043 (first live run, level 48: three wipes at the step 147/148 approach, the sludges 12222 and lurkers 12223 of the
    first pass's walk 640.0 -110.7 -> 689.9 -107.1). Leg 0's first pass walked through packs the plan only pulled on its way back.
    The migration pulls them first, west to east, each from a stand of the plan's own walk, and nothing else changes.
    Round 2 (live check marp-139, level 50): the walk 138-144 met the Deeprot packs and group 54 before their pulls, the tricksters
    waited on a stand for a patroller that never walks, and the 207-254 detour walked into the endlessly respawning Spewed Larva;
    the first pass now pulls those packs plain first, the tricksters are plain, and the detour and group 18 are gone."""
    errors = []
    stands = os.path.join(ROOT, 'sql', 'world', MP_STANDS)
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_LIVE139)
    base = os.path.join(ROOT, 'sql', 'world', MP_BASE)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), \d+,", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple leg 0')
    if re.findall(r"`leg` = (\d+)", code) != ['0', '0']:
        errors.append('the migration deletes other rows than maraudon_purple leg 0 (steps and units)')
    before, before_units, legs0 = _replay_plan([base], 'maraudon_purple')
    steps, units, legs = _replay_plan([base, stands, mig], 'maraudon_purple')
    again, again_units, _ = _replay_plan([base, stands, mig, mig], 'maraudon_purple')
    if steps != again or units != again_units:
        errors.append('the migration is not idempotent')
    if legs != legs0 or legs != 6:
        errors.append(f'the plan has {legs} legs after the migration, {legs0} before')
    head = header_counts(mig, 'maraudon_purple')
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    if head != (legs, len(steps), pulls, len(units)):
        errors.append(f'the header counts {head} are not the rows {(legs, len(steps), pulls, len(units))}')
    for key, s in before.items():
        if key[0] != 0 and steps.get(key) != s:
            errors.append(f'leg {key[0]} seq {key[1]} changed')
    if [u for u in before_units if int(u['leg']) != 0] != [u for u in units if int(u['leg']) != 0]:
        errors.append('the unit rows of legs 1-5 changed')
    leg0 = sorted(k[1] for k in steps if k[0] == 0)
    if leg0 != list(range(len(leg0))):
        errors.append('leg 0 seq is not 0..n-1')
        return errors
    for u in units:
        if (int(u['leg']), int(u['seq'])) not in steps:
            errors.append(f"unit row leg {u['leg']} seq {u['seq']} has no step")
    # rows 0-138 are the old rows
    for seq in range(139):
        a, b = dict(steps[(0, seq)]), dict(before[(0, seq)])
        if a != b:
            errors.append(f'leg 0 seq {seq} changed (the block starts after it)')
            break
    old_pulls = [before[(0, s)] for s in MP_DROPPED_OLD]
    if any(r['kind'] != 'pull' for r in old_pulls):
        errors.append('the old pull rows named by MP_DROPPED_OLD are not pulls any more: the test is stale')
    # the nine pulls: where they are, in order, and how they are pulled
    owner = {}
    for u in units:
        if int(u['leg']) == 0:
            owner.setdefault(int(u['seq']), []).append((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)))
    seq_of = {}
    for name, spawns, is_stand, stand_pt in MP_PACKS:
        want = sorted((e, round(x, 3), round(y, 3)) for e, x, y in spawns)
        hits = [s for s, us in owner.items() if sorted(us) == want and steps[(0, s)]['kind'] == 'pull']
        if len(hits) != 1:
            errors.append(f'{name}: {len(hits)} pull rows carry its unit rows (want one)')
            continue
        seq_of[name] = hits[0]
    # every old dropped pack is owned exactly once, and no unit row of leg 0 is listed twice
    flat = [(int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in units if int(u['leg']) == 0]
    dup = sorted(set(x for x in flat if flat.count(x) > 1 and x[0] not in (12237,)))
    if dup:
        errors.append(f'a unit is owned by two rows: {dup[:4]}')
    old_owned = collections_counter([(int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in before_units
                                     if int(u['leg']) == 0 and int(u['seq']) in MP_DROPPED_OLD])
    new_owned = collections_counter([x for name, sp, _, _ in MP_PACKS for x in ((e, round(a, 3), round(b, 3)) for e, a, b in sp)])
    if old_owned != new_owned:
        errors.append(f'the block owns {sum(new_owned.values())} unit rows, the dropped rows owned {sum(old_owned.values())}: {sorted((old_owned - new_owned).items())[:3]} / {sorted((new_owned - old_owned).items())[:3]}')
    if len(seq_of) != len(MP_PACKS):
        return errors
    order = [seq_of[p[0]] for p in MP_PACKS]
    if order != sorted(order):
        errors.append(f'the packs are not pulled west to east in the plan order: {order}')
    for name, spawns, is_stand, stand_pt in MP_PACKS:
        seq = seq_of[name]
        row = steps[(0, seq)]
        flagged = int(row['flags']) & MP_STAND_FLAG != 0
        if flagged != is_stand:
            errors.append(f'{name}: stand flag {flagged}, want {is_stand}')
        if not is_stand:
            continue
        # the stand: the move row right before the pull ('pull stand') at the stand point, a full rest at the same point before it
        mv = steps.get((0, seq - 1), {'kind': ''})
        rest = steps.get((0, seq - 2), {'kind': ''})
        if mv['kind'] != 'move' or abs(float(mv['x']) - stand_pt[0]) > 0.01 or abs(float(mv['y']) - stand_pt[1]) > 0.01:
            errors.append(f'{name}: the row before its pull is not the move to its stand {stand_pt}')
        if rest['kind'] != 'rest' or int(rest['flags']) != MP_REST_FLAG or _mp_xyz(rest) != _mp_xyz(mv):
            errors.append(f'{name}: no full rest at its stand before the move to it')
        d = [math.hypot(x - stand_pt[0], y - stand_pt[1]) for _, x, y in spawns]
        lane_unit = name.startswith('patrol')
        if not lane_unit and not (MP_WAKE_YD + 1.0 <= min(d) <= MP_SHOT_YD):
            errors.append(f'{name}: the stand is {min(d):.1f} yd from its nearest unit (want {MP_WAKE_YD + 1:g}-{MP_SHOT_YD:g}: out of its wake range, in shot)')
    # the patrol is pulled first from its stand and waited for two laps; group 56 after it
    pat = seq_of['patrol 12223 + 12237']
    wait = steps.get((0, pat + 1))
    if not wait or wait['kind'] != 'wait_clear' or int(wait['timeout_s']) != 300 or float(wait['radius']) != 10.0:
        errors.append('the patrol pull is not followed by a 300 s wait_clear of radius 10 (two laps of lane 800546520)')
    if not (seq_of['group 55 sludges'] < pat < seq_of['group 56 lurker'] < seq_of['west sludges']):
        errors.append('the order group 55, patrol, group 56, west sludges is broken')
    # no walk before a pack's pull row comes within the wake range of its units (the first pass's mistake), but its own stand's
    first = min(seq_of.values())
    last = max(seq_of.values())
    pos = []
    for s in range(first - 2, last + 1):
        r = steps[(0, s)]
        if r['kind'] == 'move' or (r['kind'] == 'pull' and not int(r['flags']) & MP_STAND_FLAG):
            pos.append((s, _mp_xyz(r)))
    for name, spawns, is_stand, stand_pt in MP_PACKS:
        if name.startswith('patrol'):
            continue
        seq = seq_of[name]
        for (s0, a), (s1, b) in zip(pos, pos[1:]):
            if s1 > seq:
                break
            if s1 == seq or (not is_stand and s1 == seq - 1):
                continue          # the plain pull's own walk into it (its last move and the pull)
            dist = min(_mp_seg(x, y, a, b) for _, x, y in spawns)
            if dist < MP_WAKE_YD:
                errors.append(f'{name}: the walk to row {s1} passes {dist:.1f} yd from its units before its pull (row {seq})')
    # plan_clearance on the rows the migration changed
    import plan_clearance as PC
    st, un = _mp_clearance_inputs(steps, units)
    back = [s for (l, s), r in steps.items() if l == 0 and 'back west over the cleared corridor' in r['comment']]
    # round 2: every row past the block that the migration added or changed (the 12221 stretch's stands, patrol and merged joiners)
    sig = lambda r: (r['kind'], round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3), float(r['radius']), int(r['flags']),
                     int(r['timeout_s']), r['entries'], r['comment'])
    def units_by_row(us):
        d = {}
        for u in us:
            d.setdefault((int(u['leg']), int(u['seq'])), []).append((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)))
        return {k: tuple(sorted(v)) for k, v in d.items()}
    old_sigs = collections_counter([(sig(r), units_by_row(before_units).get(k, ())) for k, r in before.items() if k[0] == 0])
    new_ub = units_by_row(units)
    changed = [k[1] for k, r in sorted(steps.items()) if k[0] == 0 and k[1] > last
               and (sig(r), new_ub.get(k, ())) not in old_sigs]
    if len(changed) < MP_ROUND2_MIN_ROWS:
        errors.append(f'only {len(changed)} rows past the first block are new or changed (want at least {MP_ROUND2_MIN_ROWS}): the round-2 rows are gone')
    scope = PC.scope_rows((0, first, last), (0, min(back) - 2, max(back) + 1), *[(0, c, c) for c in changed])
    pins = _mp_pins_before_camps(pins_path)
    errs, _ = PC.clearance(st, un, 349, scope=scope, waive=pins)
    errors.extend('plan_clearance: ' + e for e in errs)
    if PC.unused_pins(pins, st, un, 349, scope=scope):
        errors.append('plan_clearance pins that no finding needs: ' + str(PC.unused_pins(pins, st, un, 349, scope=scope)))
    errs0, _ = PC.clearance(st, un, 349, scope=scope)
    # ratchet: the draft route past seq 206 still has findings (vines 12218-12220, critters 2914, lanes no row pulls); none may be added
    all_errs, _ = PC.clearance(st, un, 349, scope=PC.scope_rows(0))
    if len(all_errs) > MP_LEG0_ERR_BASELINE:
        errors.append(f'plan_clearance finds {len(all_errs)} errors in leg 0, more than the {MP_LEG0_ERR_BASELINE} the migration leaves')
    if not errs0:
        errors.append('the pins file holds pins but plan_clearance finds nothing without them')
    # mesh points: every move row of the block and of the walk back is on the probed list
    probe = []
    for line in open(mesh_path or MP_MESH, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        probe.append((kind, float(x), float(y), float(z), float(off)))
    needed = [(s, steps[(0, s)]) for s in list(range(first - 2, last + 1)) + back + changed]
    for s, r in needed:
        if r['kind'] == 'move' or (r['kind'] == 'pull' and not int(r['flags']) & MP_STAND_FLAG):
            x, y, z = _mp_xyz(r)
            hit = [p for p in probe if p[0] == r['kind'] and abs(p[1] - x) < 0.01 and abs(p[2] - y) < 0.01 and abs(p[3] - z) < 0.01]
            if not hit:
                errors.append(f'leg 0 seq {s} ({x:g} {y:g} {z:g}) is not on the mesh probe list')
            elif hit[0][4] > 1.0:
                errors.append(f'leg 0 seq {s} is {hit[0][4]:.2f} yd off the mesh')
    # round 2: no leg-0 row walks near the Spewed Larva's path, and no unit row of it or of group 18's vines
    nodes = []
    for line in open(os.path.join(ROOT, 'data', 'plans', 'paths-map349.tsv'), encoding='utf-8'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 5 and c[0] == MP_LARVA_PATH:
            nodes.append((float(c[2]), float(c[3])))
    if len(nodes) < 2:
        errors.append(f'path {MP_LARVA_PATH} is gone')
    else:
        segs = list(zip(nodes, nodes[1:] + nodes[:1]))
        close = sorted((min(_mp_seg(float(s['x']), float(s['y']), a, b) for a, b in segs), k[1])
                       for k, s in steps.items() if k[0] == 0)
        if close and close[0][0] < MP_LARVA_CLEAR_YD:
            d, seq = close[0]
            errors.append(f'leg 0 seq {seq} is {d:.1f} yd from it: ' + MP_LARVA_LOOP)
    for u in units:
        if int(u['leg']) == 0 and (int(u['entry']) == MP_LARVA_ENTRY or
                                   (int(u['entry']) == 12220 and abs(float(u['x']) - 887.305) < 0.01
                                    and abs(float(u['y']) + 278.695) < 0.01)):
            errors.append(MP_LARVA_LOOP)
    # the recommended level, in the migration, the SQL README and the plan notes
    if 'Recommended level 50 for this plan' not in text:
        errors.append('the migration header does not carry the recommended level 50')
    readme = open(os.path.join(ROOT, 'sql', 'README.md'), encoding='utf-8').read()
    row = [l for l in readme.splitlines() if MP_STANDS in l]
    if len(row) != 1 or 'recommended level 50' not in row[0]:
        errors.append('forever/sql/README.md has no row for the migration that says "recommended level 50"')
    notes = open(os.path.join(ROOT, 'docs', 'PLANS-159-NOTES.md'), encoding='utf-8').read()
    if MP_STANDS[:13] not in notes or 'Recommended level 50' not in notes:
        errors.append('forever/docs/PLANS-159-NOTES.md has no paragraph for the migration with the recommended level')
    return errors


# The two patrol lanes of leg 0 whose loops cross the walks and pulls of steps 384-541 (clearance findings on its head).
MP_LANE_SPAWNS = ((13142, 20054693, 'lane 800546930'), (11792, 20054733, 'lane 800547330'))
MP_LANE_STEPS = {
    (0, 384): ('pull', 639.610, -261.650, -52.780, 7.000, 0, '13142', 'pull group 48'),
    (0, 415): ('pull', 637.870, -313.860, -51.570, 5.000, 0, '12217,12216,11791,11792', 'pull group 57'),
    (0, 549): ('move', 607.020, -380.380, -52.020, 0.000, 0, '', 'approach path (its pull moved to step 415)'),
    (0, 550): ('pull', 619.170, -352.110, -51.980, 5.000, 0, '13141', 'pull group 68'),
}
MP_LANE_UNITS = {
    (0, 384): ((0, 13142, 639.614, -261.649, -52.779, 'pack', ''),
               (1, 13142, 704.780, -354.567, -52.019, 'patrol', ''),
               (2, 13142, 617.453, -354.993, -52.019, 'patrol', 'lane 800546930')),
    (0, 415): ((0, 12217, 638.003, -308.511, -51.936, 'pack', ''),
               (1, 12216, 638.632, -312.248, -51.987, 'pack', ''),
               (2, 11791, 634.602, -314.308, -50.962, 'pack', ''),
               (3, 12217, 640.746, -315.845, -51.982, 'pack', ''),
               (4, 11791, 637.383, -318.413, -50.984, 'pack', ''),
               (5, 11792, 607.021, -380.379, -52.019, 'patrol', 'lane 800547330')),
    (0, 549): (),
    (0, 550): ((0, 13141, 620.877, -349.230, -51.936, 'pack', ''),),
}


def _mp_lane_step(row):
    """A step row as a comparable tuple: kind, point, radius, flag bits, entries, comment."""
    return (row['kind'], round(float(row['x']), 3), round(float(row['y']), 3), round(float(row['z']), 3),
            round(float(row['radius']), 3), int(row['flags']), row['entries'], row['comment'])


def _mp_lane_unit(row):
    """A unit row as a comparable tuple: idx, entry, point, role, comment."""
    return (int(row['idx']), int(row['entry']), round(float(row['x']), 3), round(float(row['y']), 3),
            round(float(row['z']), 3), row['role'], row['comment'])


def test_maraudon_purple_lane_patrols(mig=None):
    """TBF #1043, live head abd5c0189: two patrol lanes of leg 0 cross pull ground for ~150 steps because their patrollers are
    pulled only at the end of the leg. Lane 800546930 (Deeprot Tangler 13142, spawn 20054693 at 617.453 -354.993) passes 5.4 yd
    from step 384's units and 0.0-9.9 yd from the walks and pulls at 385-386, 414-416, 425-429, 507-511 and 539-541; lane
    800547330 (11792, spawn 20054733 at 607.021 -380.379) passes 2.4-6.7 yd from step 415's units and the same walks. Each
    patroller now belongs to the first pull whose ground its lane crosses (groups 48 and 57), step 549 loses its own pull and
    becomes a move, and group 68 keeps only its 13141. Nothing else changes; the migration is idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_LANE_PATROLS)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple leg 0')
    if re.findall(r"`leg` = (\d+)", code) != ['0'] * 7:
        errors.append('the migration deletes other rows than maraudon_purple leg 0 (four unit keys and three step rows)')
    steps, units = final_plan('maraudon_purple',
                              skip=('rests_ambush_stand', 'floor_stand_lake', 'lone_lurkers', 'camps_first_rotgrip',
                                    'group55_stand'))
    old_steps, old_units = final_plan('maraudon_purple',
                                       skip=('lane_patrols', 'rests_ambush_stand', 'floor_stand_lake', 'lone_lurkers',
                                             'camps_first_rotgrip', 'group55_stand'))
    for key, want in MP_LANE_STEPS.items():
        row = steps.get(key)
        got = None if row is None else _mp_lane_step(row)
        if got != want:
            errors.append(f'leg {key[0]} seq {key[1]} is {got}, want {want}')
    for key, want in MP_LANE_UNITS.items():
        got = tuple(_mp_lane_unit(u) for u in sorted((u for u in units if (int(u['leg']), int(u['seq'])) == key),
                                                     key=lambda u: int(u['idx'])))
        if got != want:
            errors.append(f'the unit rows of leg {key[0]} seq {key[1]} are {got}, want {want}')
        if [r[0] for r in got] != list(range(len(got))):
            errors.append(f'the unit idx of leg {key[0]} seq {key[1]} is not 0..{len(got) - 1}')
    # no later unit row stands on either patroller's spawn: the lane dies where its pull stands, not at a late row
    spawns, _paths = P.read_spawns(349)
    by_guid = {s['guid']: s for s in spawns}
    for entry, guid, lane in MP_LANE_SPAWNS:
        if guid not in by_guid:
            errors.append(f'the spawn {guid} of {lane} is gone')
            continue
        s = by_guid[guid]
        for u in units:
            if int(u['leg']) != 0 or int(u['seq']) <= 415:
                continue
            if math.hypot(float(u['x']) - s['x'], float(u['y']) - s['y']) < 0.6 and int(u['entry']) == entry:
                errors.append(f"leg 0 seq {u['seq']} still stands on the spawn {guid} of {lane}")
    # every other row of every leg, and the header counts, are the plan without this file
    for key in sorted(set(steps) | set(old_steps)):
        if key in MP_LANE_STEPS:
            continue
        if steps.get(key) != old_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed')
    inside = lambda u: int(u['leg']) == 0 and int(u['seq']) in {384, 415, 549, 550}
    if [u for u in old_units if not inside(u)] != [u for u in units if not inside(u)]:
        errors.append('a unit row outside the four rows changed')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    head = header_counts(mig, 'maraudon_purple')
    if head != (legs, len(steps), pulls, len(units)):
        errors.append(f'the header counts {head} are not the rows {(legs, len(steps), pulls, len(units))}')
    # idempotent: applying the file twice leaves the same rows
    rows1, units1 = apply_migration(old_steps, old_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    return errors


# The two rests before the crossroads (both on the step-117 fight's point), the ambush through it, the two rests before the lane
# 800545800 patrol pull, and the lane 800543360 stand moved onto the step-207 pull centre (live run marap-r3-2331).
MP_CROSSROADS = (741.867, -332.000, -50.528)
MP_PATROL_RESTS = (758.133, -136.533, -56.395)
MP_LANE_STAND_POINT = (810.777, -253.192, -60.538)
MP_CROSSROADS_LANES = ('800546820', '800546930', '800547210', '800547330')
MP_PATROL_LANE = '800545800'
MP_LANE_PATH = '800543360'
MP_RESTS_ROWS = {
    (0, 118): ('rest', 0, 741.867, -332.000, -50.528, 0.000, 0, 0, 0, 0, '',
               'rest to the ordinary lines first where the step-117 fight left the party; the full rest after it then has its own '
               '60 s (marap-r3-2331 step 121: the mage walked into the crossroads at 34 % mana and died to a stealthed 11792)'),
    (0, 119): ('rest', 0, 741.867, -332.000, -50.528, 0.000, 0, 0, 1048576, 0, '',
               'rest to the full lines before the crossroads of the 11792 and 13142 lanes (27.5 yd from lane 800546820, the nearest '
               'hostile lane)'),
    (0, 120): ('move', 0, 692.242, -325.948, -51.393, 0.000, 0, 0, 0, 0, '', 'approach path (the old seq 118 point)'),
    (0, 121): ('pull', 0, 656.000, -319.200, -51.861, 5.000, 0, 0, 1, 0, '11792',
               'walk through the crossroads as an ambush: the stealthed 11792 of lanes 800547210 / 800547330 fight where they show '
               '(marap-r3-2331 step 121: Mxmag killed at 658.9 -320.4)'),
    (0, 186): ('rest', 0, 758.133, -136.533, -56.395, 0.000, 0, 0, 0, 0, '',
               'rest to the ordinary lines first, 29.7 yd from lane 800545800 (marap-r3-2331 step 188: the full rest at 766.7 -146.2, '
               '16.8 yd from the lane, hit its 60 s cap at 45 % mana)'),
    (0, 187): ('rest', 0, 758.133, -136.533, -56.395, 0.000, 0, 0, 1048576, 0, '',
               'rest to the full lines before the patrol pull, off its lane'),
    (0, 188): ('move', 0, 766.667, -146.209, -56.166, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 217): ('move', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 0, 0, '',
               'to the lane 800543360 stand on the group 207 spot (marap-r3-2331 step 221: the old stand 792.1 -218.8 is 32.7 yd '
               'from the lap, which never came into shot)'),
    (0, 218): ('rest', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 0, 0, '',
               'rest to the ordinary lines first at the patrol stand'),
    (0, 219): ('rest', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 1048576, 0, '',
               'rest to the full lines before the pull (no fight forward past the stand)'),
    (0, 220): ('move', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 0, 0, '', 'pull stand'),
    (0, 221): ('pull', 0, 820.605, -234.961, -74.672, 5.000, 0, 0, 8192, 0, '12221',
               'pull patrol (path 800543360) from the group 207 spot, 25.1 yd from its lap node 820.6 -235.0 (marap-r3-2331 step 221: '
               'never in shot from 792.1 -218.8, and the plain fallback walked the tank into the lower basin)'),
    (0, 222): ('wait_clear', 0, 810.777, -253.192, -60.538, 10.000, 0, 0, 0, 300, '',
               'wait for the patrol (path 800543360): two laps'),
}
MP_RESTS_UNITS = {
    (0, 121, 0): (11792, 665.035, -340.498, -52.486, 'patrol', 'lane 800547210'),
    (0, 121, 1): (11792, 607.021, -380.379, -52.019, 'patrol', 'lane 800547330'),
}


def test_maraudon_purple_rests_ambush_stand(mig=None):
    """TBF #1043, live run marap-r3-2331 (level 50, plan 1513 rows, until step 570): three member deaths and two pauses.

    Step 121: the step-117 walk met group 61's pack and left the mage at 33-34 % mana for the crossroads where lanes 800547210
    and 800547330 (stealthed 11792) meet lanes 800546820 and 800546930; he died to a 11792 at 658.9 -320.4, and the plan pulled
    those 11792 only at steps 415/416. Steps 118 and 119 are now two rests on the step-117 point (the ordinary lines, then the
    full lines, so the full rest has its own 60 s) and step 121 walks the crossroads as an ambush (flag 1, kPlanFlagAmbush) with
    both 11792 spawns as its units; the later pulls stay. Step 188's full rest hit its 60 s cap at 45 % mana 16.8 yd from lane
    800545800: an ordinary rest at 758.1 -136.5 (29.7 yd from the lane) now comes first. The lane 800543360 stand 792.1 -218.8
    never saw its patroller (32.7 yd from the lane's nearest node) and the plain fallback walked the tank into the lower basin:
    the stand moves to the step-207 pull centre 810.8 -253.2, 25.1 yd from the lane's node 820.6 -235.0 and 22.2 yd from the
    pull's own patroller. Six legs, 1513 steps, 139 pull groups and 397 unit rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_RESTS_AMBUSH)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple leg 0')
    steps, units = final_plan('maraudon_purple', skip=('floor_stand_lake', 'lone_lurkers', 'camps_first_rotgrip',
                                                       'group55_stand'))
    base, base_units = final_plan('maraudon_purple',
                                  skip=('rests_ambush_stand', 'floor_stand_lake', 'lone_lurkers', 'camps_first_rotgrip',
                                        'group55_stand'))

    def sig(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), str(r['comment']))

    for key, want in MP_RESTS_ROWS.items():
        row = steps.get(key)
        got = None if row is None else sig(row)
        if got != want:
            errors.append(f'leg {key[0]} seq {key[1]} is {got}, want {want}')
    for key in sorted(set(steps) | set(base)):
        if key not in MP_RESTS_ROWS and steps.get(key) != base.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed')
    new_units = [u for u in units if (int(u['leg']), int(u['seq'])) == (0, 121)]
    got = tuple(_mp_lane_unit(u) for u in sorted(new_units, key=lambda u: int(u['idx'])))
    want = tuple((idx,) + value for (leg, seq, idx), value in sorted(MP_RESTS_UNITS.items()))
    if got != want:
        errors.append(f'the unit rows of leg 0 seq 121 are {got}, want {want}')
    if [u for u in units if (int(u['leg']), int(u['seq'])) != (0, 121)] != base_units:
        errors.append('a unit row other than the two new seq 121 rows changed')
    leg0 = sorted(k[1] for k in steps if k[0] == 0)
    if leg0 != list(range(len(leg0))):
        errors.append('leg 0 seq is not 0..n-1')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    if (legs, len(steps), pulls, len(units)) != (6, 1513, 139, 397):
        errors.append(f'the plan has {(legs, len(steps), pulls, len(units))} (legs, steps, pulls, units), not (6, 1513, 139, 397)')
    head = header_counts(mig, 'maraudon_purple')
    if head != (legs, len(steps), pulls, len(units)):
        errors.append(f'the header counts {head} are not the rows {(legs, len(steps), pulls, len(units))}')

    def nodes_of(lane):
        out = []
        for line in open(os.path.join(ROOT, 'data', 'plans', 'paths-map349.tsv'), encoding='utf-8'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 5 and c[0] == lane:
                out.append((float(c[2]), float(c[3]), float(c[4])))
        return out

    lanes = {lane: nodes_of(lane) for lane in MP_CROSSROADS_LANES + (MP_PATROL_LANE, MP_LANE_PATH)}
    for lane, nodes in lanes.items():
        if not nodes:
            errors.append(f'path {lane} is gone from the map 349 path list')
    # the rests stand on the step-117 fight's point, 25 yd or more (2D) from every node of the four crossroads lanes
    old_117 = _mp_xyz(base[(0, 117)])
    if _mp_xyz(steps[(0, 117)]) != old_117:
        errors.append('leg 0 seq 117 moved: the two rests belong on its point')
    if _mp_xyz(steps[(0, 118)]) != old_117 or _mp_xyz(steps[(0, 119)]) != old_117:
        errors.append('the two rests are not on the old seq 117 point')
    if tuple(round(v, 3) for v in old_117) != MP_CROSSROADS:
        errors.append(f'the old seq 117 point is {old_117}, not the crossroads point {MP_CROSSROADS}')
    for lane in MP_CROSSROADS_LANES:
        if lanes[lane]:
            d = min(math.hypot(n[0] - old_117[0], n[1] - old_117[1]) for n in lanes[lane])
            if d < 25.0:
                errors.append(f'the crossroads rests are {d:.1f} yd from a node of lane {lane} (want 25 or more)')
    # the ambush row: flags exactly 1, the two 11792 spawns as its units, and the later pulls unchanged
    row = steps[(0, 121)]
    if (row['kind'], int(row['flags']), str(row['entries']), round(float(row['radius']), 3)) != ('pull', 1, '11792', 5.0):
        errors.append(f"leg 0 seq 121 is kind {row['kind']!r}, flags {row['flags']}, entries {row['entries']!r}, radius "
                      f"{row['radius']}: not an ambush pull of the 11792")
    spawns, _paths = P.read_spawns(349)
    by_guid = {s['guid']: s for s in spawns}
    for guid in (20054721, 20054733):
        s = by_guid.get(guid)
        if s is None:
            errors.append(f'the spawn {guid} is gone from the map 349 spawn list')
            continue
        hit = [u for u in new_units if int(u['entry']) == int(s['entry'])
               and math.dist((float(u['x']), float(u['y']), float(u['z'])), (s['x'], s['y'], s['z'])) <= 0.6]
        if len(hit) != 1:
            errors.append(f'the ambush row has {len(hit)} unit rows on the spawn {guid} (want one)')
    for seq in (415, 416):
        if steps.get((0, seq)) != base.get((0, seq)):
            errors.append(f'leg 0 seq {seq} changed: its 11792 pull stays')
        inside = [u for u in units if (int(u['leg']), int(u['seq'])) == (0, seq)]
        was = [u for u in base_units if (int(u['leg']), int(u['seq'])) == (0, seq)]
        if inside != was:
            errors.append(f'the unit rows of leg 0 seq {seq} changed')
    # the rests before the lane 800545800 patrol pull stand on the old seq 185 point, 25 yd or more from the lane
    old_185 = _mp_xyz(base[(0, 185)])
    if tuple(round(v, 3) for v in old_185) != MP_PATROL_RESTS:
        errors.append(f'the old seq 185 point is {old_185}, not {MP_PATROL_RESTS}')
    if _mp_xyz(steps[(0, 186)]) != old_185 or _mp_xyz(steps[(0, 187)]) != old_185:
        errors.append('the two rests are not on the old seq 185 point')
    if lanes[MP_PATROL_LANE]:
        d = min(math.hypot(n[0] - old_185[0], n[1] - old_185[1]) for n in lanes[MP_PATROL_LANE])
        if d < 25.0:
            errors.append(f'the rests before the patrol pull are {d:.1f} yd from a node of lane {MP_PATROL_LANE} (want 25 or more)')
    # the lane 800543360 stand: on the step-207 point, 22 yd or more (3D) from the pull's own units, 27 yd or less from the lane
    stand = MP_LANE_STAND_POINT
    for seq in (217, 218, 219, 220, 222):
        if tuple(round(v, 3) for v in _mp_xyz(steps[(0, seq)])) != stand:
            errors.append(f'leg 0 seq {seq} is not at the new stand {stand}')
    if tuple(round(v, 3) for v in _mp_xyz(base[(0, 207)])) != stand:
        errors.append('the new stand is not the step-207 pull point')
    u221 = [u for u in units if (int(u['leg']), int(u['seq'])) == (0, 221)]
    if len(u221) != 2:
        errors.append(f'leg 0 seq 221 has {len(u221)} unit rows, not its two patrollers')
    for u in u221:
        d = math.dist(stand, (float(u['x']), float(u['y']), float(u['z'])))
        if d < 22.0:
            errors.append(f'the stand {stand} is {d:.1f} yd 3D from a seq 221 unit (want 22 or more)')
    if lanes[MP_LANE_PATH]:
        d = min(math.dist(stand, n) for n in lanes[MP_LANE_PATH])
        if d > 27.0:
            errors.append(f'the stand {stand} is {d:.1f} yd 3D from the lane {MP_LANE_PATH} (want 27 or less)')
    old221 = dict(base[(0, 221)])
    old221['comment'] = MP_RESTS_ROWS[(0, 221)][-1]
    if steps[(0, 221)] != old221:
        errors.append('leg 0 seq 221 changed more than its comment')
    # idempotent, and the file on the plan without it is the final plan
    rows1, units1 = apply_migration(base, base_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or units1 != units:
        errors.append('the migration on the plan without it is not the final plan')
    return errors


# Maraudon (purple) leg 0's basin floor stand for the lane 800543360 patrol (pulled after 12224) and the dropped lake hydra
# detours of legs 3 and 4 (live run marap-full6-1240).
MP_FLOOR_STAND_LAKE = '2026_12_11_68_tortoisebots_plan_maraudon_purple_floor_stand_lake.sql'
MP_FLOOR_STAND = (807.0, -224.0, -76.36)
MP_FLOOR_LANE_NODE = (820.605, -234.961, -74.672)
MP_FLOOR_GROUP_235 = {20054328: (830.777, -197.865, -74.758), 20054333: (844.032, -203.739, -76.285),
                     20054335: (840.053, -208.914, -75.575), 20054343: (837.412, -199.512, -75.097),
                     20054569: (833.022, -205.855, -74.772)}
MP_FLOOR_LAKE_14_15 = ('shore point: the lake detour to hydra groups 14/15 (12207 on the lake floor, z -207/-209) dropped, '
                       'a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)')
MP_FLOOR_LAKE_3_4 = ('shore point: the lake detour to hydra groups 3/4 (12207 on the lake floor, z -205/-206) dropped, '
                     'a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)')
MP_FLOOR_ROWS = {
    (0, 217): ('move', 0, 789.333, -213.333, -64.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 218): ('move', 0, 787.467, -208.800, -64.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 219): ('move', 0, 784.907, -201.546, -68.128, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 220): ('rest', 0, 784.907, -201.546, -68.128, 0.000, 0, 0, 1048576, 0, '',
               'rest to the full lines before the pull (no fight forward past the stand)'),
    (0, 221): ('move', 0, 784.907, -201.546, -68.128, 0.000, 0, 0, 0, 0, '', 'pull stand'),
    (0, 222): ('pull', 0, 804.199, -200.599, -77.066, 5.000, 0, 0, 8192, 0, '12224', 'pull 12224 pack (1) from a stand'),
    (0, 223): ('move', 0, 784.267, -199.733, -68.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 224): ('move', 0, 784.533, -198.133, -69.728, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 225): ('move', 0, 788.267, -192.000, -72.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 226): ('move', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 227): ('rest', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '',
               'rest to the ordinary lines first, 39 yd from lane 800543360'),
    (0, 228): ('rest', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 1048576, 0, '',
               'rest to the full lines before the patrol pull (no fight forward past the stand)'),
    (0, 229): ('move', 0, 807.000, -224.000, -76.360, 0.000, 0, 0, 0, 0, '', 'pull stand'),
    (0, 230): ('pull', 0, 820.605, -234.961, -74.672, 5.000, 0, 0, 8192, 0, '12221',
               'pull patrol (path 800543360) from the basin floor stand F (17.5 yd from its lap node, 31.7 yd from group 235, '
               '12224 dead) (marap-full6-1240 step 221: the ledge stand 810.8 -253.2 never saw the floor, and the plain fallback '
               'fought next to group 235)'),
    (0, 231): ('wait_clear', 0, 807.000, -224.000, -76.360, 10.000, 0, 0, 0, 300, '',
               'wait for the patrol (path 800543360): two laps'),
    (0, 232): ('move', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'approach path'),
    (0, 233): ('rest', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 1048576, 0, '',
               'rest to the full lines before the pull (no fight forward past the stand)'),
    (0, 234): ('move', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'pull stand'),
    (3, 250): ('move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', MP_FLOOR_LAKE_14_15),
    (3, 251): ('move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', MP_FLOOR_LAKE_14_15),
    (3, 252): ('move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', MP_FLOOR_LAKE_14_15),
    (4, 31): ('move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', MP_FLOOR_LAKE_3_4),
    (4, 32): ('move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', MP_FLOOR_LAKE_3_4),
    (4, 33): ('move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', MP_FLOOR_LAKE_3_4),
}
MP_FLOOR_UNITS = {
    (0, 222): ((0, 12224, 804.199, -200.599, -77.066, 'pack', ''),),
    (0, 230): ((0, 12221, 822.136, -234.405, -74.588, 'pack', ''), (1, 12221, 817.915, -237.508, -74.518, 'pack', '')),
}


def test_maraudon_purple_floor_stand_lake(mig=None):
    """TBF #1043, live run marap-full6-1240 (level 48, until step 1157 of 1512): the lane 800543360 patrol never came into shot
    from the ledge stand 810.8 -253.2 (step 221 paused at 69 s; the stand is 14 yd above the basin floor and the lip hides it),
    and the plain fallback re-pulled the pair mid-lane next to group 235 (two member deaths). The plan pulls 12224 first, then
    walks to the floor stand F 807.0 -224.0 -76.36 (probed on the v16 mesh: snap 0.56 yd, complete hops to R and to the lap node)
    17.5 yd from the lane's node and 31.7 yd from group 235. Leg 3 seq 250-252 and leg 4 seq 31-33 detoured into the lake to two
    12207 spawns on the lake floor (z -205/-209, 10+ yd under the surface): swim off, so the steps pause on liquid. Both detours
    become their shore point and their four unit rows go. 6 legs, 1513 steps, 135 pull groups, 393 unit rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_FLOOR_STAND_LAKE)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', str(leg)) for leg in (0, 3, 4)}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple legs 0, 3 and 4')
    if set(re.findall(r"(?:INSERT INTO|DELETE FROM) `(\w+)`", code)) != {'ai_dungeon_step', 'ai_dungeon_step_unit'}:
        errors.append('the migration writes another table than the step and unit rows')
    steps, units = final_plan('maraudon_purple', skip=('lone_lurkers', 'camps_first_rotgrip', 'group55_stand'))
    base, base_units = final_plan('maraudon_purple', skip=('floor_stand_lake', 'lone_lurkers', 'camps_first_rotgrip',
                                                           'group55_stand'))

    def sig(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), str(r['comment']))

    for key, want in MP_FLOOR_ROWS.items():
        row = steps.get(key)
        got = None if row is None else sig(row)
        if got != want:
            errors.append(f'leg {key[0]} seq {key[1]} is {got}, want {want}')
    for key in sorted(set(steps) | set(base)):
        if key not in MP_FLOOR_ROWS and steps.get(key) != base.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed')
    for key, want in MP_FLOOR_UNITS.items():
        got = tuple(_mp_lane_unit(u) for u in sorted((u for u in units if (int(u['leg']), int(u['seq'])) == key),
                                                     key=lambda u: int(u['idx'])))
        if got != want:
            errors.append(f'the unit rows of leg {key[0]} seq {key[1]} are {got}, want {want}')
    for leg, seqs in ((3, (250, 251, 252)), (4, (31, 32, 33))):
        left = [u for u in units if int(u['leg']) == leg and int(u['seq']) in seqs]
        if left:
            errors.append(f'the dropped lake detour of leg {leg} still has unit rows: {left}')
    rewritten = set(MP_FLOOR_ROWS) | {(0, 235)}
    kept = lambda u: (int(u['leg']), int(u['seq'])) not in rewritten
    order = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))
    if sorted((u for u in units if kept(u)), key=order) != sorted((u for u in base_units if kept(u)), key=order):
        errors.append('a unit row outside the rewritten rows changed')
    for leg in sorted({k[0] for k in steps}):
        seqs = sorted(k[1] for k in steps if k[0] == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} seq is not 0..n-1')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    counts = (legs, len(steps), pulls, len(units))
    if counts != (6, 1513, 135, 393):
        errors.append(f'the plan has {counts} (legs, steps, pulls, units), not (6, 1513, 135, 393)')
    head = header_counts(mig, 'maraudon_purple')
    if head != counts:
        errors.append(f'the header counts {head} are not the rows {counts}')
    # the floor stand F: near the patrol's lap node, well clear of group 235
    if tuple(round(v, 3) for v in _mp_xyz(steps[(0, 229)])) != MP_FLOOR_STAND:
        errors.append(f"leg 0 seq 229 is not the probed floor stand {MP_FLOOR_STAND}")
    for row in (steps[(0, 231)],):
        if tuple(round(v, 3) for v in _mp_xyz(row)) != MP_FLOOR_STAND:
            errors.append('the wait_clear is not on the floor stand')
    if steps[(0, 229)]['kind'] != 'move' or steps[(0, 230)]['kind'] != 'pull' \
            or int(steps[(0, 230)]['flags']) != 8192 or steps[(0, 230)]['entries'] != '12221':
        errors.append('leg 0 seq 229 is not a plain move directly before the stand pull of the patrol')
    got = sorted((int(u['entry']),) + tuple(round(float(u[c]), 3) for c in 'xyz')
                 for u in units if (int(u['leg']), int(u['seq'])) == (0, 235))
    want = sorted((12221,) + point for point in MP_FLOOR_GROUP_235.values())
    if got != want:
        errors.append(f'the group 235 unit rows of leg 0 seq 235 are {got}, not the five 12221 spawns {want}')
    for guid, point in MP_FLOOR_GROUP_235.items():
        d = math.dist(MP_FLOOR_STAND, point)
        if d < 25.0:
            errors.append(f'the floor stand is {d:.1f} yd 3D from group 235 unit {guid} (want 25 or more)')
    d = math.dist(MP_FLOOR_STAND, MP_FLOOR_LANE_NODE)
    if d > 28.5:
        errors.append(f'the floor stand is {d:.1f} yd 3D from lane node {MP_FLOOR_LANE_NODE} (want 28.5 or less)')
    # the changed rows bring no clearance error
    span = PC.scope_rows((0, 217, 235), (3, 249, 254), (4, 30, 35))
    for f in PC.clearance_findings(steps, units, 349, scope=span):
        if f.level == 'error':
            errors.append(f'the final plan carries a clearance error on leg {f.leg} seq {f.seq}: {f.text}')
    # idempotent, and the file on the plan without it is the final plan
    rows1, units1 = apply_migration(base, base_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or units1 != units:
        errors.append('the migration on the plan without it is not the final plan')
    return errors


# The three lone Cavern Lurkers of leg 0 whose stand pulls never drew a fight (live run marap-full8-2137).
MP_LONE_LURKERS = '2026_12_12_84_tortoisebots_plan_maraudon_purple_lone_lurkers.sql'
MP_LONE_ENTRY = 12223
MP_LONE_SPAWNS = {158: 20054662, 166: 20054655, 180: 20054641}
MP_LONE_CLEAR_YD = 25.0
MP_LONE_ROWS = {
    (0, 158): ('pull', 0, 617.370, -99.960, -57.420, 7.000, 0, 0, 0, 0, '12223',
               'pull group 56 (lone Cavern Lurker 20054662, random wander, no path) as a plain pull '
               '(marap-full8-2137: its stand pull drew no fight and paused 600 s)'),
    (0, 166): ('pull', 0, 699.160, -89.090, -57.500, 5.000, 0, 0, 0, 0, '12223',
               'pull group 40 (lone Cavern Lurker 20054655, random wander, no path) as a plain pull '
               '(marap-full8-2137: its stand pull drew no fight and paused 600 s)'),
    (0, 180): ('pull', 0, 765.097, -112.538, -57.417, 5.000, 0, 0, 0, 0, '12223',
               'pull 12223 approach (lone Cavern Lurker 20054641, random wander, no path) as a plain pull '
               '(marap-full8-2137: its stand pull drew no fight and paused 600 s twice)'),
}


def test_maraudon_purple_lone_lurkers(mig=None):
    """TBF #1043, live run marap-full8-2137 (level 48, until step 180 of 1512): four pauses at stand pulls whose only unit is one
    Cavern Lurker 12223 (seq 158 once, seq 166 once, seq 180 twice: "did not come within sight of the stand in 600 s"). The three
    spawns (20054662 617.4 -100.0, 20054655 699.2 -89.1, 20054641 765.1 -112.5) are random wanderers (movetype 1, path 0), the only
    members of their formations, so they are no lane patrollers and their rows become plain pulls; the rests and pull stands before
    them stay, no unit row changes. 6 legs, 1513 steps, 135 pull groups, 393 unit rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_LONE_LURKERS)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple leg 0')
    if set(re.findall(r"(?:INSERT INTO|DELETE FROM) `(\w+)`", code)) != {'ai_dungeon_step'}:
        errors.append('the migration writes another table than the step rows')
    dels = re.findall(r"DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = (\d+);", code)
    if dels != ['158', '166', '180']:
        errors.append(f'the migration deletes {dels}, not leg 0 seq 158, 166 and 180')
    steps, units = final_plan('maraudon_purple', skip=('camps_first_rotgrip', 'group55_stand'))
    base, base_units = final_plan('maraudon_purple', skip=('lone_lurkers', 'camps_first_rotgrip', 'group55_stand'))

    def sig(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), str(r['comment']))

    for key, want in MP_LONE_ROWS.items():
        row = steps.get(key)
        got = None if row is None else sig(row)
        if got != want:
            errors.append(f'leg {key[0]} seq {key[1]} is {got}, want {want}')
    for key in sorted(set(steps) | set(base)):
        if key not in MP_LONE_ROWS and steps.get(key) != base.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed')
    if units != base_units:
        errors.append('a unit row changed')
    for leg in sorted({k[0] for k in steps}):
        seqs = sorted(k[1] for k in steps if k[0] == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} seq is not 0..n-1')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    counts = (legs, len(steps), pulls, len(units))
    if counts != (6, 1513, 135, 393):
        errors.append(f'the plan has {counts} (legs, steps, pulls, units), not (6, 1513, 135, 393)')
    head = header_counts(mig, 'maraudon_purple')
    if head != counts:
        errors.append(f'the header counts {head} are not the rows {counts}')
    # idempotent, and the file on the plan without it is the final plan
    rows1, units1 = apply_migration(base, base_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or units1 != units:
        errors.append('the migration on the plan without it is not the final plan')
    # no patroller: each changed row stands on a random wanderer (movetype 1, path 0) of the map's spawn list
    spawns, paths = P.read_spawns(349)
    by_guid = {s['guid']: s for s in spawns}
    lurkers = {}
    for key in sorted(MP_LONE_ROWS):
        here = [u for u in units if (int(u['leg']), int(u['seq'])) == key]
        if len(here) != 1:
            errors.append(f'leg {key[0]} seq {key[1]} has {len(here)} unit rows, not its one lurker')
            continue
        u = here[0]
        point = (float(u['x']), float(u['y']), float(u['z']))
        lurkers[key] = point
        if int(u['entry']) != MP_LONE_ENTRY:
            errors.append(f"leg {key[0]} seq {key[1]} stands on entry {u['entry']}, not Cavern Lurker {MP_LONE_ENTRY}")
        s = by_guid.get(MP_LONE_SPAWNS[key[1]])
        if s is None:
            errors.append(f'spawn {MP_LONE_SPAWNS[key[1]]} is gone from spawns-map349.tsv')
            continue
        d = math.dist(point, (s['x'], s['y'], s['z']))
        if s['entry'] != int(u['entry']) or d > 1.0:
            errors.append(f'the unit row of leg {key[0]} seq {key[1]} names no spawn of entry {u["entry"]} within 1 yd '
                          f'(spawn {s["guid"]}: {d:.2f} yd, entry {s["entry"]})')
        if s['move'] != 1 or s['path'] != 0:
            errors.append(f'spawn {s["guid"]} of leg {key[0]} seq {key[1]} is movetype {s["move"]}, path {s["path"]}, '
                          'not a random wanderer (movetype 1, path 0)')
    # the plain pull stands clear of every pack and lane still alive there: a spawn is dead at a step when a pull's unit row at
    # or before that step names it
    pull_units = []
    for u in units:
        key = (int(u['leg']), int(u['seq']))
        step = steps.get(key)
        if step is not None and step['kind'] == 'pull':
            pull_units.append((key, int(u['entry']), (float(u['x']), float(u['y']), float(u['z']))))

    def dead_at(key):
        return {s['guid'] for s in spawns
                if any(k <= key and e == s['entry'] and math.dist(w, (s['x'], s['y'], s['z'])) <= 1.0
                       for k, e, w in pull_units)}

    for key in sorted(lurkers):
        point = lurkers[key]
        dead = dead_at(key)
        alive = [s for s in spawns if s['guid'] not in dead and s['guid'] != MP_LONE_SPAWNS[key[1]]]
        near = min(alive, key=lambda s: math.dist(point, (s['x'], s['y'], s['z'])))
        nd = math.dist(point, (near['x'], near['y'], near['z']))
        lane = None
        for s in alive:
            for node in paths.get(s['path'], ()):
                d = math.dist(point, node)
                if lane is None or d < lane[0]:
                    lane = (d, s['path'])
        print(f'leg {key[0]} seq {key[1]}: nearest alive spawn {near["guid"]} ({near["entry"]}) at {nd:.1f} yd; '
              + (f'nearest alive lane node {lane[0]:.1f} yd (path {lane[1]})' if lane else 'no alive lane'))
        if nd < MP_LONE_CLEAR_YD:
            errors.append(f'leg {key[0]} seq {key[1]} pulls its lurker {nd:.1f} yd 3D from the living {near["entry"]} '
                          f'{near["guid"]} (want {MP_LONE_CLEAR_YD} or more)')
        for s in alive:
            if s['path'] == 0:
                continue
            for node in paths.get(s['path'], ()):
                d = math.dist(point, node)
                if d < MP_LONE_CLEAR_YD:
                    errors.append(f'leg {key[0]} seq {key[1]} pulls its lurker {d:.1f} yd 3D from a node of lane '
                                  f'{s["path"]} (spawn {s["guid"]})')
    # the changed rows bring no clearance error, and the whole plan's findings are the plan without the file's
    pins = _mp_pins_before_camps(MP_PINS)
    for f in PC.clearance_findings(steps, units, 349, waive=pins, scope=PC.scope_rows((0, 150, 190))):
        if f.level == 'error':
            errors.append(f'the final plan carries a clearance error on leg {f.leg} seq {f.seq}: {f.text}')
    errs, warns = PC.clearance(steps, units, 349, waive=pins)
    old_errs, old_warns = PC.clearance(base, base_units, 349, waive=pins)
    if (len(errs), len(warns)) != (len(old_errs), len(old_warns)):
        errors.append(f'the plan has {(len(errs), len(warns))} clearance errors and warnings, the plan without the file '
                      f'{(len(old_errs), len(old_warns))}')
    return errors


# The two satyr camps of leg 0 pulled before the walk north past them, and Rotgrip's lake-bed row dropped.
MP_CAMPS_FIRST = '2026_12_12_91_tortoisebots_plan_maraudon_purple_camps_first_rotgrip.sql'
MP_CAMPS_C44 = 'pull group 44: before the walk north past it (marap-s6-0716)'
MP_CAMPS_C45 = ('pull group 45: before the walk north past it; its Trickster, Sprites and Corruptor killed Mrmag at '
                'step 139 (marap-s6-0716)')
# leg 0's new seq -> the seq it copies from the plan without this file: 135 is camp 44's approach, 136 its pull, 137-140 the
# walks back, 141 camp 45's pull; 142-375 are the old 135-368 and 376-569 the old 377-570 (the old detour 369-376 is gone).
MP_CAMPS_REMAP = {135: 369, 136: 370, 137: 371, 138: 372, 139: 373, 140: 374, 141: 375}
MP_CAMPS_REMAP.update({new: old for new, old in zip(range(142, 376), range(135, 369))})
MP_CAMPS_REMAP.update({new: old for new, old in zip(range(376, 570), range(377, 571))})
MP_CAMPS_GROUP44 = (20054631, 20054629, 20054633, 20054632, 20054630, 20054634)
MP_CAMPS_GROUP45 = (20054592, 20054591, 20054626, 20054613, 20054627, 20054618, 20054585, 20054586)
MP_CAMPS_SATYRS = {11791, 11792, 12216, 12217}
MP_CAMPS_WALK = (143, 145)    # the walk north past the camps: the segments into 143, 144 and 145 (142 -> 145)
MP_CAMPS_PULLS = (146, 147)   # group 43's and group 42's pull points past it
MP_CAMPS_CLEAR_YD = 15.0      # nothing alive this close to the walk or to those pull points
MP_CAMPS_SATYR_YD = 25.0      # no living satyr this close: the wake range of a level-48 creature
MP_CAMPS_MIN_UNIT_YD = 17.0   # measured: 13142 20054589, 17.1 yd from the walk 142-143
MP_CAMPS_MIN_LANE_YD = 56.0   # measured: lane 800546840, 56.0 yd from the walk 142-143
MP_CAMPS_MIN_SATYR_YD = 51.3  # measured: 11792 20054675, 51.4 yd from the walk 142-143
# group 55's two wandering sludges as a stand pull from the plan's own walk point, after a full rest on group 53's point.
MP_GROUP55_STAND = '2026_12_12_93_tortoisebots_plan_maraudon_purple_group55_stand.sql'
MP_GROUP55_REST = (638.280, -163.950, -53.270)
MP_GROUP55_STAND_POINT = (629.031, -147.929, -52.878)
MP_GROUP55_REST_COMMENT = "rest point: group 53's own point, 37.4/39.6 yd from group 55's sludges (marap-full1-1050)"
MP_GROUP55_REST_ROW_COMMENT = ('rest to the full lines before group 55 (marap-full1-1050: its plain pull came 1 s after '
                               'group 53\'s fight)')
MP_GROUP55_STAND_COMMENT = 'pull stand for group 55: 49.3 yd from the lone Cavern Lurker 20054662, 51 yd from lane 800546520'
MP_GROUP55_PULL_COMMENT = ('pull group 55 (two wandering sludges) from the stand at seq 152, held off lane 800546520 and the '
                           'lone lurker 20054662 (marap-full1-1050)')
MP_GROUP55_CLEAR_YD = 25.0       # every living pack and patrol lap stays this far from the rest point and the stand
MP_GROUP55_OLD_CLEAR_YD = 32.0   # the stand check's own proof: the plain pull's fight point was this close to both
MP_GROUP55_LANE = 800546520
MP_GROUP55_LURKER = 20054662
MP_GROUP55_CRITTER = 2914
MP_GROUP55_SNAKE = 20054665   # the Snake's spawn (entry 2914), 12.5 yd from the stand
MP_GROUP55_PINS = {(0, 162, 'pack', 20054662): 23.0, (0, 193, 'join', 800545800): 12.5}
# leg 0's seq in this file's numbering -> the seq of the plan before it: 150/151 are new, 152/153 replace
# 150/151, and 154-571 are the old 152-569.
MP_GROUP55_REMAP = {seq: seq - 2 for seq in range(152, 572)}


def _mp_pins_before_group55(path=None):
    """The plan's clearance pins in the numbering of the plan before the group55 stand migration: that file moves leg 0 seq 152
    and up by +2, so the pin keys of the rows it moved go back to their old seq (the pins are a row's, not a number's)."""
    return {(leg, MP_GROUP55_REMAP.get(seq, seq), kind, ident): v
            for (leg, seq, kind, ident), v in PC.load_pins(path or MP_PINS).items()}


def _mp_pins_before_camps(path=None):
    """The plan's clearance pins in the numbering of the plan before the camps-first migration: that file's leg 0 rows from 135
    up are renumbered, so the pin keys of the rows it moved go back to their old seq (the pins are a row's, not a number's)."""
    return {(leg, MP_CAMPS_REMAP.get(MP_GROUP55_REMAP.get(seq, seq), seq), kind, ident): v
            for (leg, seq, kind, ident), v in PC.load_pins(path or MP_PINS).items()}


def test_maraudon_purple_camps_first_rotgrip(mig=None):
    """TBF #1043, live run marap-s6-0716 (level 48, AutoCc off, stall guards on, no prekill, steps 0-143): one death. Rows
    (0,135)-(0,138) walked 689.333 -248.8 -> 689.333 -189.6 between the satyr camps 44 and 45, which the plan pulled only at
    the end of the leg (rows 370 and 375): group 45's 11791, 12216 x3 and 12217 killed Mrmag at step 139, whose fight end read
    "engaged none; kills 0" because group 43's own pack was not the fight. Both camps now die before that walk (44 at 136, 45
    at 141) from the old detour's own points, the walk follows them, and the detour rows 369-376 are gone.
    Live run marap-s7-0716 stopped at (4,106) Rotgrip 13596: he patrols the lake bed at z -199..-207 while the party's floor
    is z -108..-128, 70+ yd straight down, so no stand within 25 yd exists and kPlanFlagSkipUnreachable cannot help (the
    approach pauses a boss on its no-way path whatever the flag says); he gates no door and his lane lies below every walk,
    so his row and its unit row are dropped and no swim run code is added. 6 legs, 1511 steps, 135 pull groups, 392 unit
    rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_CAMPS_FIRST)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple leg 0')
    dels = sorted(re.findall(r"DELETE FROM `(ai_dungeon_step(?:_unit)?)` WHERE `plan` = 'maraudon_purple' AND `leg` = (\d+) "
                             r"AND `seq` (>=|=) (\d+);", code))
    want_dels = sorted([('ai_dungeon_step_unit', '0', '>=', '135'), ('ai_dungeon_step', '0', '>=', '135'),
                        ('ai_dungeon_step_unit', '4', '=', '106'), ('ai_dungeon_step', '4', '=', '106')])
    if dels != want_dels:
        errors.append(f'the migration deletes {dels}, not leg 0 from seq 135 and leg 4 seq 106 of both tables')
    steps, units = final_plan('maraudon_purple', skip='group55_stand')
    before, before_units = final_plan('maraudon_purple', skip=('camps_first_rotgrip', 'group55_stand'))

    def sig(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), str(r['comment']))

    def usig(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])

    # leg 0 is the table: 135-141 copy the old detour's rows, 142-375 the old 135-368 and 376-569 the old 377-570
    for seq in range(135):
        if (0, seq) not in steps or sig(steps[(0, seq)]) != sig(before[(0, seq)]):
            errors.append(f'leg 0 seq {seq} is not the plan\'s own row (the block starts at 135)')
            break
    for seq, old in sorted(MP_CAMPS_REMAP.items()):
        row, old_row = steps.get((0, seq)), before.get((0, old))
        if row is None or old_row is None:
            errors.append(f'leg 0 seq {seq} is missing (its old row {old} is not in the plan without the file)')
            continue
        got, want = sig(row), sig(old_row)
        comment = {136: MP_CAMPS_C44, 141: MP_CAMPS_C45}.get(seq, want[-1])
        if got[:-1] != want[:-1] or got[-1] != comment:
            errors.append(f'leg 0 seq {seq} is not old seq {old} (the comment of 136 and 141 is its own): {got} vs '
                          f'{want[:-1] + (comment,)}')
    if (0, 570) in steps or (0, 569) not in steps:
        errors.append('leg 0 does not end at seq 569')
    # legs 1-3 and 5 and leg 4 seq 0-105 are the plan without the file; Rotgrip's row is gone
    for key, row in sorted(before.items()):
        if key[0] == 0 or key == (4, 106):
            continue
        if steps.get(key) != row:
            errors.append(f'leg {key[0]} seq {key[1]} changed (only leg 0 and Rotgrip\'s row may)')
            break
    if (4, 106) in steps or [u for u in units if (int(u['leg']), int(u['seq'])) == (4, 106)]:
        errors.append('leg 4 seq 106 (Rotgrip 13596) and its unit row are still in the plan')
    want_units = []
    for u in before_units:
        leg, seq = int(u['leg']), int(u['seq'])
        if (leg, seq) == (4, 106):
            continue
        if leg == 0 and seq >= 135:
            hits = [new for new, old in MP_CAMPS_REMAP.items() if old == seq]
            if len(hits) != 1:
                errors.append(f'old leg 0 seq {seq} is not copied by the table')
                continue
            seq = hits[0]
        want_units.append((leg, seq) + usig(u)[2:])
    if sorted(want_units) != sorted(usig(u) for u in units):
        errors.append('the unit rows are not the old rows with leg 0 seq 135 and up moved and Rotgrip\'s dropped')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for s in steps.values() if s['kind'] == 'pull')
    counts = (legs, len(steps), pulls, len(units))
    if counts != (6, 1511, 135, 392):
        errors.append(f'the plan has {counts} (legs, steps, pulls, units), not (6, 1511, 135, 392)')
    head = header_counts(mig, 'maraudon_purple')
    if head != counts:
        errors.append(f'the header counts {head} are not the rows {counts}')
    for leg in sorted({k[0] for k in steps}):
        seqs = sorted(k[1] for k in steps if k[0] == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} seq is not 0..n-1')

    # both camps are pulled before the walk: 44 at 136 and 45 at 141, and nothing of them moves again
    spawns, paths = P.read_spawns(349)
    owner, _per_row = PC.owners_of(units, spawns, paths, 15.0)
    for guid in MP_CAMPS_GROUP44:
        if owner.get(guid) != (0, 136):
            errors.append(f'spawn {guid} of group 44 is owned by {owner.get(guid)}, not (0, 136)')
    for guid in MP_CAMPS_GROUP45:
        if owner.get(guid) != (0, 141):
            errors.append(f'spawn {guid} of group 45 is owned by {owner.get(guid)}, not (0, 141)')
    if 20054676 in owner:
        errors.append(f'11792 20054676 is owned by {owner[20054676]}: it was a living joiner before this file too')
    for guid, key in ((20054635, (0, 146)), (20054660, (0, 147))):
        if owner.get(guid) != key:
            errors.append(f'spawn {guid} moved to {owner.get(guid)}, not {key}')

    # the walk north and the two pull points past it stand clear of everything still alive there: a spawn lives until the row
    # that pulls it (no owner: the whole plan), a lane until its last patroller's row
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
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

    def alive(o, q):
        return o is None or o > q

    def nearest(q, unit_yd, lane_yd):
        """((yd, spawn, entry) of the nearest living unit, of the nearest living satyr, (yd, path) of the nearest living lane)."""
        best_u = best_s = best_l = None
        for s in spawns:
            if not alive(owner.get(s['guid']), q):
                continue
            d = unit_yd((s['x'], s['y'], s['z']))
            if best_u is None or d < best_u[0]:
                best_u = (d, s['guid'], s['entry'])
            if s['entry'] in MP_CAMPS_SATYRS and (best_s is None or d < best_s[0]):
                best_s = (d, s['guid'], s['entry'])
        for pid, lsegs in lane_segs.items():
            if not alive(lane_end.get(pid), q):
                continue
            for a, b in lsegs:
                d = lane_yd(a, b)
                if best_l is None or d < best_l[0]:
                    best_l = (d, pid)
        return best_u, best_s, best_l

    def point(seq):
        r = steps[(0, seq)]
        return (float(r['x']), float(r['y']), float(r['z']))

    prev = point(134)
    seen = {}
    for seq in range(134, 149):
        r = steps[(0, seq)]
        here = point(seq)
        if r['kind'] == 'move':
            a, b = prev, here
            unit_yd = lambda p, a=a, b=b: PC._seg_point_z(p, a, b, 8.0)
            lane_yd = lambda c, d, a=a, b=b: PC._seg_seg(a, b, c, d, 8.0)
            what = f'walk {a[0]:.3f} {a[1]:.3f} {a[2]:.2f} -> {b[0]:.3f} {b[1]:.3f} {b[2]:.2f}'
        else:
            x, y, z = here
            unit_yd = lambda p, x=x, y=y, z=z: math.hypot(p[0] - x, p[1] - y) if abs(p[2] - z) <= 8.0 else 1e9
            lane_yd = lambda c, d, h=here: PC._seg_point_z(h, c, d, 8.0)
            what = f'pull point {x:.3f} {y:.3f} {z:.2f}'
        bu, bs, bl = nearest((0, seq), unit_yd, lane_yd)
        print(f'leg 0 seq {seq} ({r["kind"]}, {what}): nearest living unit {bu[2]} {bu[1]} at {bu[0]:.1f} yd, satyr '
              f'{bs[2]} {bs[1]} at {bs[0]:.1f} yd, lane {bl[1]} at {bl[0]:.1f} yd')
        if MP_CAMPS_WALK[0] <= seq <= MP_CAMPS_WALK[1] or seq in MP_CAMPS_PULLS:
            seen[seq] = (bu, bs, bl)
            if bu[0] < MP_CAMPS_CLEAR_YD:
                errors.append(f'leg 0 seq {seq}: the living {bu[2]} {bu[1]} is {bu[0]:.1f} yd from the walk or pull point '
                              f'(want {MP_CAMPS_CLEAR_YD:.0f} or more)')
            if bl[0] < MP_CAMPS_CLEAR_YD:
                errors.append(f'leg 0 seq {seq}: the living lane {bl[1]} is {bl[0]:.1f} yd from the walk or pull point '
                              f'(want {MP_CAMPS_CLEAR_YD:.0f} or more)')
            if bs[0] < MP_CAMPS_SATYR_YD:
                errors.append(f'leg 0 seq {seq}: the living satyr {bs[2]} {bs[1]} is {bs[0]:.1f} yd from the walk or pull '
                              f'point (want {MP_CAMPS_SATYR_YD:.0f} or more)')
        if r['kind'] != 'pull' or not int(r['flags']) & MP_STAND_FLAG:
            prev = here   # a move and a plain pull take the party there; a stand pull fights from the stand
    if len(seen) != len(MP_CAMPS_PULLS) + MP_CAMPS_WALK[1] - MP_CAMPS_WALK[0] + 1:
        errors.append(f'the walk and pull-point rows the run walks are {sorted(seen)}, not 143-147')
    for name, key in (('unit', 0), ('lane', 2), ('satyr', 1)):
        low = min(v[key][0] for v in seen.values())
        floor = {'unit': MP_CAMPS_MIN_UNIT_YD, 'lane': MP_CAMPS_MIN_LANE_YD, 'satyr': MP_CAMPS_MIN_SATYR_YD}[name]
        print(f'the walk 142-145 and the pull points 146/147: nearest living {name} {low:.1f} yd')
        if low < floor:
            errors.append(f'the walk north and the pull points past it come {low:.1f} yd from a living {name}, closer than '
                          f'the recorded {floor:.1f} yd')

    # the rows bring no clearance error: the plan's counts are the plan without the file's, up and down the block
    pins = _mp_pins_before_group55()
    errs, warns = PC.clearance(steps, units, 349, waive=pins)
    old_errs, old_warns = PC.clearance(before, before_units, 349, waive=pins)
    scoped = sum(1 for f in PC.clearance_findings(steps, units, 349, waive=pins, scope=PC.scope_rows((0, 130, 150)))
                 if f.level == 'error')
    scoped_before = sum(1 for f in PC.clearance_findings(before, before_units, 349, waive=pins,
                                                         scope=PC.scope_rows((0, 130, 150))) if f.level == 'error')
    print(f'the plan: {len(errs)} clearance errors, {len(warns)} warnings (leg 0 seq 130-150: {scoped} errors); without the '
          f'file: {len(old_errs)} errors, {len(old_warns)} warnings ({scoped_before})')
    if len(errs) > len(old_errs):
        errors.append(f'the plan has {len(errs)} clearance errors, more than the {len(old_errs)} of the plan without the file')
    if scoped > scoped_before:
        errors.append(f'leg 0 seq 130-150 has {scoped} clearance errors, more than the {scoped_before} without the file')

    # the file on the plan without it is the final plan, twice
    rows1, units1 = apply_migration(before, before_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or sorted(map(str, units1)) != sorted(map(str, units)):
        errors.append('the migration on the plan without it is not the final plan')
    return errors


def test_maraudon_purple_group55_stand(mig=None):
    """TBF #1043, live run marap-full1-1050 (level 48, AutoCc off, stall guards on, from step 0, no prekill): step 151 was a
    plain pull of group 55's two random-wander Creeping Sludges from 621.88 -129.25, its fight held 27-31 yd from the stealthed
    lone Cavern Lurker 20054662 and 30 yd from the west end node of lane 800546520, and the members chased north into both (12
    deaths, 3 pauses: the tank by a Cavern Lurker 12223, the hunter by a sludge, the mage by Putridus Tricksters four times).
    marap-s9-0955 reached that row 1 s after group 53's fight (party min 83 %) with no rest row. The sludges are now a stand
    pull from the plan's own walk point 629.031 -147.929 (old seq 150), after a full rest on group 53's own point 638.28
    -163.95 (the old seq 149 pull point), and the rows after them keep their order. 6 legs, 1513 steps, 135 pull groups, 392
    unit rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_GROUP55_STAND)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration writes rows of another plan or leg than maraudon_purple leg 0')
    dels = sorted(re.findall(r"DELETE FROM `(ai_dungeon_step(?:_unit)?)` WHERE `plan` = 'maraudon_purple' AND `leg` = (\d+) "
                             r"AND `seq` (>=|=) (\d+);", code))
    want_dels = sorted([('ai_dungeon_step_unit', '0', '>=', '150'), ('ai_dungeon_step', '0', '>=', '150')])
    if dels != want_dels:
        errors.append(f'the migration deletes {dels}, not leg 0 from seq 150 of both tables')
    steps, units = final_plan('maraudon_purple')
    before, before_units = final_plan('maraudon_purple', skip='group55_stand')

    def sig(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), str(r['comment']))

    def usig(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])

    # 1. the four rows the migration writes: the rest point and the rest, then the old walk point and the old pull row
    old150, old151 = sig(before[(0, 150)]), sig(before[(0, 151)])
    want = {150: ('move', 0, MP_GROUP55_REST[0], MP_GROUP55_REST[1], MP_GROUP55_REST[2], 0.0, 0, 0, 0, 0, '',
                  MP_GROUP55_REST_COMMENT),
            151: ('rest', 0, MP_GROUP55_REST[0], MP_GROUP55_REST[1], MP_GROUP55_REST[2], 0.0, 0, 0, 1048576, 0, '',
                  MP_GROUP55_REST_ROW_COMMENT),
            152: old150[:-1] + (MP_GROUP55_STAND_COMMENT,),
            153: old151[:8] + (MP_STAND_FLAG,) + old151[9:11] + (MP_GROUP55_PULL_COMMENT,)}
    for seq in sorted(want):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
        elif sig(row) != want[seq]:
            errors.append(f'leg 0 seq {seq} is {sig(row)}, not {want[seq]}')
    # 2. every leg 0 row from 154 is the plan without the file at seq - 2, rows 0-149 and legs 1-5 are that plan's own
    for seq in range(154, 572):
        row, old_row = steps.get((0, seq)), before.get((0, seq - 2))
        if row is None or old_row is None:
            errors.append(f'leg 0 seq {seq} is missing (its old row {seq - 2} is not in the plan without the file)')
            continue
        if sig(row) != sig(old_row):
            errors.append(f'leg 0 seq {seq} is not old seq {seq - 2} unchanged: {sig(row)} vs {sig(old_row)}')
    if (0, 572) in steps or (0, 571) not in steps:
        errors.append('leg 0 does not end at seq 571')
    for seq in range(150):
        if steps.get((0, seq)) != before.get((0, seq)):
            errors.append(f'leg 0 seq {seq} changed (the migration starts at 150)')
            break
    for key, row in sorted(before.items()):
        if key[0] == 0:
            continue
        if steps.get(key) != row:
            errors.append(f'leg {key[0]} seq {key[1]} changed (only leg 0 may)')
            break
    want_units = []
    for u in before_units:
        got = list(usig(u))
        if got[0] == 0 and got[1] >= 151:
            got[1] = 153 if got[1] == 151 else got[1] + 2
        want_units.append(tuple(got))
    if sorted(want_units) != sorted(usig(u) for u in units):
        errors.append('the unit rows are not the old rows with leg 0 seq 151 and up moved (+2)')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for r in steps.values() if r['kind'] == 'pull')
    counts = (legs, len(steps), pulls, len(units))
    if counts != (6, 1513, 135, 392):
        errors.append(f'the plan has {counts} (legs, steps, pulls, units), not (6, 1513, 135, 392)')
    head = header_counts(mig, 'maraudon_purple')
    if head != counts:
        errors.append(f'the header counts {head} are not the rows {counts}')
    for leg in sorted({k[0] for k in steps}):
        seqs = sorted(k[1] for k in steps if k[0] == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} seq is not 0..n-1')

    # 3. the rest sits right after group 53's pull and the walk to it; the stand is a plain move right before the stand pull
    if steps[(0, 149)]['kind'] != 'pull' or str(steps[(0, 149)]['entries']) != '13141,13142':
        errors.append("leg 0 seq 149 is not group 53's pull")
    if steps[(0, 150)]['kind'] != 'move':
        errors.append('leg 0 seq 150 is not a move')
    if steps[(0, 151)]['kind'] != 'rest' or int(steps[(0, 151)]['flags']) != MP_REST_FLAG:
        errors.append('leg 0 seq 151 is not a rest with flags 1048576')
    if steps[(0, 152)]['kind'] != 'move' or int(steps[(0, 152)]['flags']) != 0:
        errors.append('leg 0 seq 152 is not a move with flags 0 (a move adds the authored approach to the stand pull)')
    if steps[(0, 153)]['kind'] != 'pull' or not int(steps[(0, 153)]['flags']) & MP_STAND_FLAG:
        errors.append('leg 0 seq 153 is not a stand pull (flags 8192)')

    # 4. everything still alive stays clear of the rest point and of the stand: 25 yd from every spawn within 8 yd of height
    # and from every segment of every living patrol lap (2D), the stand's own pull excepted
    spawns, paths = P.read_spawns(349)
    used = {int(u['entry']) for u in units}
    for r in steps.values():
        if int(r['entry']):
            used.add(int(r['entry']))
        if r['entries']:
            used.update(int(e) for e in str(r['entries']).split(',') if e)
    used.discard(MP_GROUP55_CRITTER)
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if len(nodes) > 1}

    def alive(s, q):
        o = owner.get(s['guid'])
        return o >= q if o is not None else s['entry'] in used

    def alive_lane(pid, q):
        return any(alive(s, q) for s in spawns if s['path'] == pid and s['entry'] in used)

    def nearest_spawn(pt, q, skip):
        best = None
        for s in spawns:
            if s['guid'] in skip or s['entry'] == MP_GROUP55_CRITTER or abs(s['z'] - pt[2]) > 8.0 or not alive(s, q):
                continue
            d = math.hypot(s['x'] - pt[0], s['y'] - pt[1])
            if best is None or d < best[0]:
                best = (d, s['guid'], s['entry'])
        return best

    def nearest_lane(pt, q):
        best = None
        for pid, segs in lane_segs.items():
            if not alive_lane(pid, q):
                continue
            d = min(PC._seg_point_z(pt, a, b, 8.0) for a, b in segs)
            if best is None or d < best[0]:
                best = (d, pid)
        return best

    own153 = set(per_row.get((0, 153), ()))
    for name, seq, point, skip in (('rest', 151, MP_GROUP55_REST, ()), ('stand', 152, MP_GROUP55_STAND_POINT, own153)):
        sp, ln = nearest_spawn(point, (0, seq), skip), nearest_lane(point, (0, seq))
        if sp is None or ln is None:
            errors.append(f'leg 0 seq {seq} ({name}): no living spawn or lane found to measure')
            continue
        print(f'leg 0 seq {seq} ({name} at {point[0]:.3f} {point[1]:.3f} {point[2]:.2f}): nearest living spawn {sp[2]} '
              f'{sp[1]} at {sp[0]:.1f} yd, living lane {ln[1]} at {ln[0]:.1f} yd')
        if sp[0] < MP_GROUP55_CLEAR_YD:
            errors.append(f'leg 0 seq {seq} ({name}): the living {sp[2]} {sp[1]} is {sp[0]:.1f} yd from it (want '
                          f'{MP_GROUP55_CLEAR_YD:.0f} or more)')
        if ln[0] < MP_GROUP55_CLEAR_YD:
            errors.append(f'leg 0 seq {seq} ({name}): the living lane {ln[1]} is {ln[0]:.1f} yd from it (want '
                          f'{MP_GROUP55_CLEAR_YD:.0f} or more)')

    # 5. the stand check's own proof: the plain pull's fight point was inside 32 yd of both the lone lurker and the lane
    old_units = [u for u in before_units if (int(u['leg']), int(u['seq'])) == (0, 151)]
    lurker = next(s for s in spawns if s['guid'] == MP_GROUP55_LURKER)
    if not old_units:
        errors.append('the plan without the file has no group 55 unit row at seq 151')
    else:
        d_lurker = min(math.hypot(float(u['x']) - lurker['x'], float(u['y']) - lurker['y']) for u in old_units)
        d_lane = min(PC._seg_point_z((float(u['x']), float(u['y']), float(u['z'])), a, b, 8.0)
                     for u in old_units for a, b in lane_segs[MP_GROUP55_LANE])
        print(f"the plain pull's fight point (old seq 151): {d_lurker:.1f} yd from the lurker {MP_GROUP55_LURKER}, "
              f'{d_lane:.1f} yd from lane {MP_GROUP55_LANE}')
        for what, d in (('the lone lurker', d_lurker), ('lane ' + str(MP_GROUP55_LANE), d_lane)):
            if d >= MP_GROUP55_OLD_CLEAR_YD:
                errors.append(f'the stand check no longer proves what it guards: {what} is {d:.1f} yd from the plain '
                              f"pull's fight point (want under {MP_GROUP55_OLD_CLEAR_YD:.0f})")

    # 6. idempotent, the file on the plan without it is the final plan, and the pins follow their rows (+2)
    rows1, units1 = apply_migration(before, before_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or sorted(map(str, units1)) != sorted(map(str, units)):
        errors.append('the migration on the plan without it is not the final plan')
    pins = PC.load_pins(MP_PINS)
    if set(pins) != set(MP_GROUP55_PINS):
        errors.append(f'the pins file holds {sorted(pins)}, not {sorted(MP_GROUP55_PINS)}')
    for key, floor in sorted(MP_GROUP55_PINS.items()):
        if key in pins and pins[key][0] != floor:
            errors.append(f'pin {key} holds {pins[key][0]} yd, not the {floor} it held before the renumbering')

    # 7. the plan's clearance findings are the plan without the file's, leg 0 seq 150 and up by +2, and nothing else: the only
    #    added line is the Snake (2914, a critter) 12.5 yd from the stand, which the plain pull's row did not stand next to
    pins_final = PC.load_pins(MP_PINS)
    pins_before = {(leg, MP_GROUP55_REMAP.get(seq, seq), kind, ident): v
                   for (leg, seq, kind, ident), v in pins_final.items()}
    fin = {(f.leg, f.seq, f.what, f.kind, f.ident, f.level)
           for f in PC.clearance_findings(steps, units, 349, waive=pins_final)}
    old = {(f.leg, f.seq, f.what, f.kind, f.ident, f.level)
           for f in PC.clearance_findings(before, before_units, 349, waive=pins_before)}
    want_clear = {(leg, seq + 2 if leg == 0 and seq >= 150 else seq, what, kind, ident, level)
                  for (leg, seq, what, kind, ident, level) in old}
    critter = {(0, 152, 'stand', 'pack', MP_GROUP55_SNAKE, 'error')}
    print(f'the plan: {len(fin)} clearance findings ({sum(1 for f in fin if f[-1] == "error")} errors); without the file: '
          f'{len(old)} ({sum(1 for f in old if f[-1] == "error")} errors); added: {sorted(fin - want_clear)}')
    if fin - want_clear - critter:
        errors.append(f'the plan adds clearance findings the file does not account for: {sorted(fin - want_clear - critter)}')
    if want_clear - fin:
        errors.append(f'the file drops clearance findings the plan without it has: {sorted(want_clear - fin)}')
    return errors


def collections_counter(items):
    import collections
    return collections.Counter(items)


def _mp_seg(px, py, a, b):
    """2D distance from the point (px, py) to the segment a-b ((x, y, z) tuples)."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    ln = dx * dx + dy * dy
    t = 0.0 if ln == 0 else max(0.0, min(1.0, ((px - a[0]) * dx + (py - a[1]) * dy) / ln))
    return math.hypot(px - a[0] - t * dx, py - a[1] - t * dy)


# uldaman leg 7's Sharpshooters' stand around the wall corner, and leg 12's lane 800283650 Stone Steward pulled alone.
ULD_CORNER = os.path.join(ROOT, 'sql', 'world', '2026_12_10_31_tortoisebots_plan_uldaman_corner_stand_lane_steward.sql')
ULD_CORNER_STAND = (7, 7)
ULD_CORNER_STAND_POINT = (-9.0, 356.0, -41.1)
ULD_CORNER_STAND_COMMENT = "pull group 4 stand (out of the Sharpshooters' sight)"
ULD_CORNER_PULL = (7, 8)
ULD_CORNER_HAND = {(7, 7), (12, 4), (12, 5), (12, 6), (12, 7)}
ULD_LANE = (12, 4)
ULD_LANE_POINT = (172.9, 246.0, -29.4)
ULD_LANE_PATH = 800283650
ULD_LANE_SPAWN = (154.882, 284.294, -26.582)
ULD_LANE_COMMENT = 'pull the lane 800283650 Stone Steward alone at its lane node, before group 2'
ULD_LANE_UNITS = {(12, 4, 0): (4860, 154.882, 284.294, -26.582, 'patrol', '')}


def test_uldaman_corner_stand_lane_steward():
    """Uldaman, live run uld-full3-0135 (2026-12-10): two wipes, and neither the pack nor the pull it blamed.

    Step 82 (leg 7 seq 7-8) stood the party at -4.4 365.0 with both 7290 Sharpshooters in open sight (20.4 / 24.7 yd), so they
    shot from their spawns, Ulrog 7291 ran at the stand and the fight drifted into group 5 (4848/4849) and Galgann's Geologist
    7030. The new stand -9.0 356.0 is 30-34 yd flat from both, behind the wall the old stand stood past. Step 130 (leg 12) held
    the lane 800283650 Stone Steward with the descent pack because its loop ends inside the pack; that Steward is now pulled
    alone at its lane node 172.9 246.0 before group 2, and group 2 loses its unit row. The migration is idempotent, moves leg 12
    seq 4-6 to 5-7 unchanged, and the header's counts are the final plan's."""
    problems = []
    if not os.path.exists(ULD_CORNER):
        return [f'{os.path.basename(ULD_CORNER)} is missing']
    text = open(ULD_CORNER, encoding='utf-8').read()
    rows, units = final_plan('uldaman')
    base, base_units = final_plan('uldaman', skip='corner_stand_lane_steward')
    as_map = lambda us: {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in us}
    # 5. idempotent: a second run of the same file writes the same rows
    again, again_units = apply_migration(rows, units, text, 'uldaman', source=os.path.basename(ULD_CORNER))
    if again != rows or as_map(again_units) != as_map(units):
        problems.append('the migration is not idempotent: a second run writes other rows')
    # 1. the two rows the migration writes
    stand = rows.get(ULD_CORNER_STAND, {})
    if stand.get('kind') != 'move':
        problems.append(f'leg 7 seq 7 is {stand.get("kind")!r}, not the stand move')
    for col, want in (('x', ULD_CORNER_STAND_POINT[0]), ('y', ULD_CORNER_STAND_POINT[1]), ('z', ULD_CORNER_STAND_POINT[2])):
        if abs(float(stand.get(col, 1e9)) - want) > 0.001:
            problems.append(f'the leg 7 seq 7 stand sets {col} = {stand.get(col)!r}, not {want}')
    if stand.get('comment') != ULD_CORNER_STAND_COMMENT:
        problems.append(f'the leg 7 seq 7 comment reads {stand.get("comment")!r}')
    lane = rows.get(ULD_LANE, {})
    for col, want in (('kind', 'pull'), ('x', ULD_LANE_POINT[0]), ('y', ULD_LANE_POINT[1]), ('z', ULD_LANE_POINT[2]),
                      ('radius', 10.0), ('entries', str(4860)), ('param', 0), ('flags', 0), ('comment', ULD_LANE_COMMENT)):
        got = lane.get(col)
        if isinstance(want, float):
            if abs(float(got) - want) > 0.001:
                problems.append(f'leg 12 seq 4 reads {col} = {got!r}, not {want!r}')
        elif got != want:
            problems.append(f'leg 12 seq 4 reads {col} = {got!r}, not {want!r}')
    for key in sorted(set(rows) | set(base)):
        if key in ULD_CORNER_HAND:
            continue
        if rows.get(key) != base.get(key):
            problems.append(f'leg {key[0]} seq {key[1]} changed although the migration only writes leg 7 seq 7 and leg 12 seq 4-7')
    for new_key, old_key in (((12, 5), (12, 4)), ((12, 6), (12, 5)), ((12, 7), (12, 6))):
        if not uld_same_row(rows.get(new_key), base.get(old_key)):
            problems.append(f'leg 12 seq {new_key[1]} is not the old leg 12 seq {old_key[1]} row, unchanged')
    # 1. the unit rows: the lane pull's one, and every other row as it was (group 2 minus its lane Steward, moved to seq 5)
    new_u, base_u = as_map(units), as_map(base_units)
    want_u = {}
    for (leg, seq, idx), u in base_u.items():
        if leg == 12 and seq in (4, 5, 6):
            if seq == 4 and idx == 4:
                continue                                   # the lane Steward's row belongs to the new seq 4 pull
            nseq, nidx = seq + 1, idx - (1 if seq == 4 and idx > 4 else 0)
        else:
            nseq, nidx = seq, idx
        want_u[(leg, nseq, nidx)] = (int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment'])
    want_u.update(ULD_LANE_UNITS)
    got_u = {k: (int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment']) for k, u in new_u.items()}
    for key in sorted(set(got_u) | set(want_u)):
        if got_u.get(key) != want_u.get(key):
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} reads {got_u.get(key)}, not {want_u.get(key)}')
    # 2. the new stand: 28-36 yd flat from both Sharpshooters, and 25+ yd (3D) from every other living creature on its floor
    spawns, paths = P.read_spawns(70)
    sx, sy, sz = float(stand.get('x', 1e9)), float(stand.get('y', 1e9)), float(stand.get('z', 1e9))
    own = [u for u in units if (int(u['leg']), int(u['seq'])) == ULD_CORNER_PULL]
    if sorted(int(u['entry']) for u in own) != [7290, 7290]:
        problems.append('leg 7 seq 8 is not the pull of the two 7290 Sharpshooters')
    flat = [math.hypot(float(u['x']) - sx, float(u['y']) - sy) for u in own]
    if any(d < 28.0 or d > 36.0 for d in flat):
        problems.append(f'the leg 7 seq 7 stand is {min(flat):.1f}-{max(flat):.1f} yd from the Sharpshooters (want 28-36)')
    owner, _per_row = PC.owners_of(units, spawns, paths)
    own_guid = {s['guid'] for s in spawns if s['entry'] == 7290
                and any(math.hypot(s['x'] - float(u['x']), s['y'] - float(u['y'])) <= ULD_OWN_TOL_YD for u in own)}
    for s in spawns:
        if s['guid'] in own_guid or abs(s['z'] - sz) > 8.0:
            continue
        o = owner.get(s['guid'])
        if o is not None and o < ULD_CORNER_STAND:
            continue
        d = math.dist((s['x'], s['y'], s['z']), (sx, sy, sz))
        if d < 25.0:
            problems.append(f'spawn {s["guid"]} (entry {s["entry"]}, {s["x"]:g} {s["y"]:g}) is {d:.1f} yd from the leg 7 seq 7 stand (want 25 or more)')
    # 3. the lane pull: on path 800283650's node, the patroller's spawn, and no earlier row on it
    nodes = paths.get(ULD_LANE_PATH)
    lane_pt = (float(lane.get('x', 1e9)), float(lane.get('y', 1e9)), float(lane.get('z', 1e9)))
    if not nodes:
        problems.append(f'map 70 has no path {ULD_LANE_PATH}')
    elif min(math.dist(n, lane_pt) for n in nodes) > 1.0:
        problems.append(f'the leg 12 seq 4 point {lane_pt} is not within 1 yd of a node of path {ULD_LANE_PATH}')
    unit_rows = [u for k, u in new_u.items() if k[0] == 12 and k[1] == ULD_LANE[1]]
    if len(unit_rows) != 1 or int(unit_rows[0]['entry']) != 4860:
        problems.append('leg 12 seq 4 does not own exactly one 4860 unit row')
    else:
        u = unit_rows[0]
        if min((math.dist((s['x'], s['y'], s['z']), (float(u['x']), float(u['y']), float(u['z'])))
                for s in spawns if s['entry'] == 4860), default=1e9) > ULD_OWN_TOL_YD:
            problems.append('map 70 has no 4860 spawn at the lane pull\'s unit row')
        for (leg, seq, idx), b in base_u.items():
            if (leg, seq) < ULD_LANE and int(b['entry']) == 4860 \
                    and math.hypot(float(b['x']) - float(u['x']), float(b['y']) - float(u['y'])) <= ULD_OWN_TOL_YD:
                problems.append(f'unit row leg {leg} seq {seq} idx {idx} already stands on the lane Steward')
    # 4. the changed rows add no clearance error: leg 7 seq 6-9 is clean, and leg 12's are the ones the moved rows bring
    span = PC.scope_rows((7, 6, 9), (12, 0, 7))
    final_errs = PC.clearance_errors(rows, units, 70, scope=span)
    head_errs = PC.clearance_errors(base, base_units, 70, scope=span)
    for e in final_errs:
        if e.startswith('leg 7 '):
            problems.append(f'the leg 7 seq 6-9 rows carry a clearance error: {e}')
    bare = lambda e: re.sub(r'\Aleg \d+ seq \d+ ', '', e)
    if sorted(map(bare, final_errs)) != sorted(map(bare, head_errs)):
        extra = sorted(set(map(bare, final_errs)) ^ set(map(bare, head_errs)))
        problems.append(f'the changed rows bring a clearance finding the plan did not have: {extra}')
    # 5. the header's counts are the final plan's
    counts = re.search(r'^-- uldaman: map 70, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', text, re.M)
    want = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    if not counts:
        problems.append('the header line "-- uldaman: map 70, N legs, N steps, N pull groups, N unit rows" is missing')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    return problems


def test_uldaman_keepers_door_split():
    """Uldaman leg 9, live run uld-full2-2203: step 113's one pull of group 4, radius 22.9, drew all five units, three of them the
    Stonevault elites 7320/7321 spawns 20027515, 20027516 and 20027518 that no row owned; nine deaths across 10-21 222-257, a wipe and the
    back-off pause at the old pull point.

    The pack is now two stand pulls off the plan's own walk: seq 9's stand pulls the three north units (seq 10), seq 11's stand
    pulls the five south units (seq 12, the three unlisted elites included); the old stand and door rows follow as seq 13 and 14.
    Every stand is 22-36 yd flat from its own units, and no unowned creature on its floor is inside 22 yd (3D); every 7320/7321
    spawn within 30 yd of the old pull point is owned by a leg 9 pull row. The migration is idempotent, and the header's counts
    are the final plan's."""
    problems = []
    if not os.path.exists(ULD_KEEPERS):
        return [f'{os.path.basename(ULD_KEEPERS)} is missing']
    text = open(ULD_KEEPERS, encoding='utf-8').read()
    rows, units = final_plan('uldaman')
    base, base_units = final_plan('uldaman', skip='keepers_door_split')
    # 5. idempotent: a second run of the same file writes the same rows
    again, again_units = apply_migration(rows, units, text, 'uldaman', source=os.path.basename(ULD_KEEPERS))
    as_map = lambda us: {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in us}
    if again != rows or as_map(again_units) != as_map(units):
        problems.append('the migration is not idempotent: a second run writes other rows')
    # 1. the six rows the migration writes, and nothing else changes
    for key, want in ULD_KEEPERS_ROWS.items():
        row = rows.get(key)
        if row is None:
            problems.append(f'the plan has no leg {key[0]} seq {key[1]} row')
            continue
        for col, value in want.items():
            got = row.get(col)
            if isinstance(value, float):
                if abs(float(got) - value) > 0.001:
                    problems.append(f'leg {key[0]} seq {key[1]} reads {col} = {got!r}, not {value!r}')
            elif got != value:
                problems.append(f'leg {key[0]} seq {key[1]} reads {col} = {got!r}, not {value!r}')
    for key in sorted(set(rows) | set(base)):
        if key in ULD_KEEPERS_HAND:
            continue
        if rows.get(key) != base.get(key):
            problems.append(f'leg {key[0]} seq {key[1]} changed although the migration only writes leg 9 seq 9-14')
    for new_key, old_key in (((9, 13), (9, 11)), ((9, 14), (9, 12))):
        if not uld_same_row(rows.get(new_key), base.get(old_key)):
            problems.append(f'leg 9 seq {new_key[1]} is not the old leg 9 seq {old_key[1]} row, unchanged')
    # 1. the unit rows: the two pulls' own, and every other unit row as it was
    new_u, base_u = as_map(units), as_map(base_units)
    for key, want in ULD_KEEPERS_UNITS.items():
        u = new_u.get(key)
        if u is None:
            problems.append(f'the plan has no unit row leg {key[0]} seq {key[1]} idx {key[2]}')
            continue
        got = (int(u['entry']), float(u['x']), float(u['y']), float(u['z']))
        if got[0] != want[0] or any(abs(a - b) > 0.001 for a, b in zip(got[1:], want[1:])):
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} reads {got}, not {want}')
        if u.get('role') != 'pack' or u.get('comment') != '':
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} is not a plain pack row: {u.get("role")!r} {u.get("comment")!r}')
    if sum(1 for k in new_u if k[0] == 9 and k[1] == 10) != len([k for k in ULD_KEEPERS_UNITS if k[1] == 10]):
        problems.append('leg 9 seq 10 does not own exactly its three north units')
    if sum(1 for k in new_u if k[0] == 9 and k[1] == 12) != len([k for k in ULD_KEEPERS_UNITS if k[1] == 12]):
        problems.append('leg 9 seq 12 does not own exactly its five south units')
    for key, u in new_u.items():
        if key[0] == 9 and key[1] in (10, 12):
            continue
        if base_u.get(key) != u:
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} changed although the migration only writes the two pulls')
    for key in base_u:
        if key[0] == 9 and key[1] in (10, 12):
            continue
        if key not in new_u:
            problems.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} is gone')
    # 2. each stand: 22-36 yd flat from its own units, no unowned creature within 22 yd (3D) on its floor
    spawns, _paths = P.read_spawns(70)
    pulls = [u for u in units if rows[(int(u['leg']), int(u['seq']))]['kind'] == 'pull']
    for stand_key, pull_key in (((9, 9), (9, 10)), ((9, 11), (9, 12))):
        stand = rows[stand_key]
        sx, sy, sz = float(stand['x']), float(stand['y']), float(stand['z'])
        own = [u for u in units if (int(u['leg']), int(u['seq'])) == pull_key]
        flat = [math.hypot(float(u['x']) - sx, float(u['y']) - sy) for u in own]
        if not flat:
            problems.append(f'leg 9 seq {pull_key[1]} has no unit rows')
        elif min(flat) < 22.0 or max(flat) > 36.0:
            problems.append(f'the leg 9 seq {stand_key[1]} stand is {min(flat):.1f}-{max(flat):.1f} yd from its units (want 22-36)')
        for s in spawns:
            if abs(s['z'] - sz) > 8.0:
                continue
            d = math.dist((s['x'], s['y'], s['z']), (sx, sy, sz))
            if d >= 22.0:
                continue
            owned = any(int(u['leg']) == 9 and (int(u['leg']), int(u['seq'])) < stand_key
                        and rows[(int(u['leg']), int(u['seq']))]['kind'] == 'pull'
                        and int(u['entry']) == s['entry']
                        and math.hypot(float(u['x']) - s['x'], float(u['y']) - s['y']) <= ULD_OWN_TOL_YD
                        for u in pulls)
            if not owned:
                problems.append(f'spawn {s["guid"]} (entry {s["entry"]}, {s["x"]:g} {s["y"]:g}) is {d:.1f} yd from the leg 9 seq '
                                f'{stand_key[1]} stand and no earlier pull row owns it')
    # 3. every 7320/7321 spawn near the old pull point is owned by a leg 9 pull row
    for s in spawns:
        if s['entry'] not in (7320, 7321):
            continue
        if math.hypot(s['x'] - ULD_KEEPERS_OLD_PULL[0], s['y'] - ULD_KEEPERS_OLD_PULL[1]) > 30.0:
            continue
        if not any(int(u['leg']) == 9 and int(u['entry']) == s['entry']
                   and math.hypot(float(u['x']) - s['x'], float(u['y']) - s['y']) <= ULD_OWN_TOL_YD for u in pulls):
            problems.append(f'spawn {s["guid"]} (entry {s["entry"]}, {s["x"]:g} {s["y"]:g}) is unowned by any leg 9 pull row')
    # 4. the header's counts are the plan this file writes (a later uldaman migration adds a step of its own)
    counts = re.search(r'^-- uldaman: map 70, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', text, re.M)
    at_file, at_file_units = final_plan('uldaman', skip='corner_stand_lane_steward')
    want = (len({k[0] for k in at_file}), len(at_file), sum(1 for r in at_file.values() if r['kind'] == 'pull'), len(at_file_units))
    if not counts:
        problems.append('the header line "-- uldaman: map 70, N legs, N steps, N pull groups, N unit rows" is missing')
    elif tuple(int(g) for g in counts.groups()) != want:
        problems.append(f'the header counts {counts.groups()} do not match the plan {want}')
    return problems


# TBF #1034: the zf-15 live run (begun at step 240) paused four times at leg 14's wait_clear: "5650 spawn 20081543 still alive at the
# spawn this wait guards". A wait_clear never pulls what it guards, so every spawn it guards must be owned by a pull or boss row before it.
# TBF #1054: the wait's other three guarded spawns (20081546, 20081548, 20081551) get pull rows of their own too, so the check needs no
# exemption for them either.
ZF_WAIT_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_09_01_tortoisebots_plan_zulfarrak_leg14_wait_pull.sql')
ZF_GUARD_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_09_03_tortoisebots_plan_zulfarrak_leg14_guards.sql')
ZF_WAIT = (14, 6)              # the stairs-base wait_clear (leg 14 seq 2 in the plan, seq 3 after #1034, seq 6 after #1054)
ZF_WAIT_SPAWN = 20081543       # the Witch Doctor (5650) at 1863.11 1199.95, random movement, 27 yd from the wait's spot
ZF_WAIT_PULL = (14, 2)         # the pull row right before the wait that owns it (a run begun past leg 10 never met leg 10 seq 17)
ZF_GUARD_PULLS = ((3, 20081548), (4, 20081551), (5, 20081546))  # TBF #1054: (leg 14 seq, guarded spawn guid), nearest first
ZF_OWN_TOL_YD = 0.6            # a unit row owns a spawn it stands on this close (the plan check's one-to-one match)
ZF_ROAM_YD = 15.0              # a mover (random or waypoint movement) is matched where the capture saw it, within this of its spawn
ZF_GUARD_TOL_YD = 1.0          # kSpawnOwnTolYd (DungeonRunPolicy.h): a spawn this close to the radius still belongs to the wait
ZF_GUARD_Z_YD = 8.0            # kWaitGuardZYd: the guarded spawn is on the wait's floor
ZF_LATE_START = (12, 0)        # the zf-15 run began at step 240 = leg 12 seq 2: no row before leg 12 ran (legs 0-11 uncleared)


def zf_final_plan(skip=None):
    """(steps {(leg, seq): row}, units [row]) of zulfarrak after the plan file and every later zulfarrak migration in filename
    order (like zf_final_rows, with the unit rows too); `skip` leaves one migration, or a tuple of them, out: the plan as it was
    before them."""
    skips = (skip,) if isinstance(skip, str) else tuple(skip or ())
    return final_plan('zulfarrak', skip=skips)


def zf_wait_guard_problems(rows, units, wait_key, accounted=()):
    """One problem per spawn the wait_clear row at `wait_key` guards that no pull or boss row before it owns. Guarded: a creature
    spawn of map 209 inside the wait's radius + 1 yd and on its floor, not on a waypoint path (the host never lets a patroller guard
    a wait). A row owns a spawn when a unit row of its entry stands on it (a mover: within ZF_ROAM_YD, where the capture saw it).
    `accounted` spawn guids are left out (the caller says why)."""
    wait = rows.get(wait_key)
    if wait is None or wait['kind'] != 'wait_clear':
        return [f'leg {wait_key[0]} seq {wait_key[1]} is not a wait_clear row']
    spawns, _paths = P.read_spawns(209)
    wx, wy, wz, radius = float(wait['x']), float(wait['y']), float(wait['z']), float(wait['radius'])
    owners = [u for u in units if (int(u['leg']), int(u['seq'])) < wait_key
              and rows[(int(u['leg']), int(u['seq']))]['kind'] in ('pull', 'boss')]
    problems = []
    for s in spawns:
        if s['path'] or s['guid'] in accounted or math.hypot(s['x'] - wx, s['y'] - wy) > radius + ZF_GUARD_TOL_YD or abs(s['z'] - wz) > ZF_GUARD_Z_YD:
            continue
        reach = ZF_ROAM_YD if s['move'] else ZF_OWN_TOL_YD
        if not any(int(u['entry']) == s['entry'] and math.hypot(float(u['x']) - s['x'], float(u['y']) - s['y']) <= reach
                   for u in owners):
            problems.append(f'spawn {s["guid"]} (entry {s["entry"]}, {s["x"]:g} {s["y"]:g}) lies in the wait\'s radius and no pull or '
                            f'boss row before leg {wait_key[0]} seq {wait_key[1]} owns it: the wait would pause on it')
    return problems


def test_zulfarrak_stairs_base_wait_guards_only_pulled_spawns():
    """TBF #1034: Zul'Farrak's stairs-base wait_clear (leg 14, radius 35) guards no spawn that no earlier row pulls, and the Witch
    Doctor spawn 20081543 that stalled the zf-15 run (begun at step 240, legs 0-11 never cleared) is pulled by the row right before
    the wait. The migration writes leg 14 only (so it merges with the leg 8, chest and Weegli migrations of other branches by
    leg/seq), keeps the wait row as it was bar its seq, and is idempotent."""
    if not os.path.exists(ZF_WAIT_FIX):
        return [f'{os.path.basename(ZF_WAIT_FIX)} is missing']
    problems = []
    text = open(ZF_WAIT_FIX, encoding='utf-8').read()
    legs = set(re.findall(r"`leg` = (\d+)", text)) | set(re.findall(r"^\('zulfarrak', (\d+),", text, re.M))
    if legs != {'14'}:
        problems.append(f'the migration writes legs {sorted(legs)}, not leg 14 only')
    rows, units = zf_final_plan()
    pre_guard_rows, pre_guard_units = zf_final_plan(skip=(ZF_GUARD_FIX, 'foot_crew_guard'))
    again_rows, again_units = zf_apply_fix(pre_guard_rows, pre_guard_units, text)
    if again_rows != pre_guard_rows or again_units != pre_guard_units:
        problems.append('the migration is not idempotent: applied a second time it changes the plan')
    old_rows, old_units = zf_final_plan(skip=(ZF_WAIT_FIX, ZF_GUARD_FIX))
    wait, was = rows.get(ZF_WAIT), old_rows[(14, 2)]
    if wait is None or {k: v for k, v in wait.items() if k != 'seq'} != {k: v for k, v in was.items() if k != 'seq'}:
        problems.append('the wait_clear row changed besides its seq')
    pull = rows.get(ZF_WAIT_PULL)
    if pull is None or pull['kind'] != 'pull' or '5650' not in pull['entries'].split(','):
        problems.append('the row right before the wait is not a pull of the Witch Doctor 5650')
    else:
        spawn = next(s for s in P.read_spawns(209)[0] if s['guid'] == ZF_WAIT_SPAWN)
        if math.hypot(float(pull['x']) - spawn['x'], float(pull['y']) - spawn['y']) > float(pull['radius']):
            problems.append(f'the pull point is farther than its radius from spawn {ZF_WAIT_SPAWN}')
        if not any((int(u['leg']), int(u['seq'])) == ZF_WAIT_PULL and int(u['entry']) == 5650 for u in units):
            problems.append('the new pull row has no unit row for the Witch Doctor')
        if not any((int(u['leg']), int(u['seq'])) == ZF_WAIT_PULL and int(u['entry']) == spawn['entry']
                   and math.hypot(float(u['x']) - spawn['x'], float(u['y']) - spawn['y']) <= ZF_OWN_TOL_YD for u in units):
            problems.append(f'the new pull row has no unit row standing on spawn {ZF_WAIT_SPAWN} (the unit row of another spawn would pass)')
    # the whole plan: every spawn the wait guards is owned by a row before it ...
    problems += zf_wait_guard_problems(rows, units, ZF_WAIT)
    # ... and in a run begun past leg 10 (no row before leg 12 ran), by a row from leg 12 on
    cut = [u for u in units if (int(u['leg']), int(u['seq'])) >= ZF_LATE_START]
    problems += ['late start: ' + p for p in zf_wait_guard_problems(rows, cut, ZF_WAIT)]
    # the check finds unowned spawns: the plan before both migrations, in a late start, names exactly these four
    old_cut = [u for u in old_units if (int(u['leg']), int(u['seq'])) >= ZF_LATE_START]
    named = zf_wait_guard_problems(old_rows, old_cut, (14, 2))
    found = sorted(int(m.group(1)) for p in named for m in [re.match(r'spawn (\d+) ', p)] if m)
    if found != sorted({ZF_WAIT_SPAWN, 20081546, 20081548, 20081551}):
        problems.append(f'the guard check does not name the four unowned spawns for the plan without the new pull rows: {named}')
    return problems


def test_zulfarrak_stairs_wait_guards_owned_1054():
    """TBF #1054: the stairs-base wait's three other guarded spawns (20081548, 20081551, 20081546) each get a plain pull row of
    their own before the wait, so the #1034 checks need no exemption. The migration writes leg 14 only, keeps seq 0-2 as they
    were, is idempotent, and the final plan passes the guard check both as a full run and as a late start; plan_clearance finds no
    error on the three new rows for leg 14."""
    if not os.path.exists(ZF_GUARD_FIX):
        return [f'{os.path.basename(ZF_GUARD_FIX)} is missing']
    problems = []
    text = open(ZF_GUARD_FIX, encoding='utf-8').read()
    legs = set(re.findall(r"`leg` = (\d+)", text)) | set(re.findall(r"^\('zulfarrak', (\d+),", text, re.M))
    if legs != {'14'}:
        problems.append(f'the migration writes legs {sorted(legs)}, not leg 14 only')
    rows, units = zf_final_plan()
    # the migration writes leg 14 row by row: its own idempotency is read on the plan without the later foot crew-guard row,
    # which it would rewrite to the move it replaces (the foot-guard test holds that row)
    guardless_rows, guardless_units = zf_final_plan(skip='foot_crew_guard')
    again_rows, again_units = zf_apply_fix(guardless_rows, guardless_units, text)
    if again_rows != guardless_rows or again_units != guardless_units:
        problems.append('the migration is not idempotent: applied a second time it changes the plan')
    was_rows, _was_units = zf_final_plan(skip=ZF_GUARD_FIX)
    for seq in (0, 1, 2):
        if rows.get((14, seq)) != was_rows.get((14, seq)):
            problems.append(f'leg 14 seq {seq} changed, it was to stay as it was')
    spawns = {s['guid']: s for s in P.read_spawns(209)[0]}
    for seq, guid in ZF_GUARD_PULLS:
        row, spawn = rows.get((14, seq)), spawns[guid]
        if row is None or row['kind'] != 'pull':
            problems.append(f'leg 14 seq {seq} is not a pull row')
            continue
        if int(row['flags']) or float(row['radius']) != 15.0 or int(row['timeout_s']):
            problems.append(f'leg 14 seq {seq} is not a plain pull (flags 0, radius 15, timeout 0)')
        if math.hypot(float(row['x']) - spawn['x'], float(row['y']) - spawn['y']) > float(row['radius']):
            problems.append(f'leg 14 seq {seq} stands farther than its radius from spawn {guid}')
        own = [u for u in units if (int(u['leg']), int(u['seq'])) == (14, seq)]
        hits = [u for u in own if int(u['entry']) == spawn['entry']
                and math.hypot(float(u['x']) - spawn['x'], float(u['y']) - spawn['y']) <= ZF_OWN_TOL_YD]
        if len(hits) != 1:
            problems.append(f'leg 14 seq {seq} has {len(hits)} unit rows standing on spawn {guid}, not exactly one')
        if any(math.hypot(float(u['x']) - float(row['x']), float(u['y']) - float(row['y'])) > float(row['radius'])
               for u in own):
            problems.append(f'leg 14 seq {seq} has a unit row outside its radius')
    problems += zf_wait_guard_problems(rows, units, ZF_WAIT)
    cut = [u for u in units if (int(u['leg']), int(u['seq'])) >= ZF_LATE_START]
    problems += ['late start: ' + p for p in zf_wait_guard_problems(rows, cut, ZF_WAIT)]
    import plan_clearance as PC
    late_rows = {k: v for k, v in rows.items() if k[0] >= ZF_LATE_START[0]}
    errs, _warns = PC.clearance(rows, units, 209, scope=PC.scope_rows(14))
    problems += [f'clearance: {e}' for e in errs if re.match(r'leg 14 seq [345] ', e)]
    errs, _warns = PC.clearance(late_rows, cut, 209, scope=PC.scope_rows(14))
    problems += [f'late-start clearance: {e}' for e in errs if re.match(r'leg 14 seq [345] ', e)]
    return problems


# zf-stairs2-0040: no row guarded Bly's crew between data 1 at 7 (wave 3 up) and 8 (the event done); the party rested at the
# ramp head while the crew fought the last phase at the stairs' foot, and Weegli died there (the End Door stays shut with him).
ZF_FOOT_GUARD = (14, 0)
ZF_FOOT_GUARD_SQL = os.path.join(ROOT, 'sql', 'world', '2026_12_10_24_tortoisebots_plan_zulfarrak_foot_crew_guard.sql')
ZF_FOOT_GUARD_SPOT = (1877.5, 1199.6, 8.9)      # leg 15 seq 1's point, at the stairs' foot
ZF_FOOT_GUARD_ENTRIES = '7787,7788,7789,8876,8877'


def test_zulfarrak_foot_crew_guard():
    """zf-stairs2-0040: between data 1 at 7 (wave 3 up) and 8 (the event done) no row guarded Bly's crew, so the party rested at
    the ramp head while the crew fought the last phase at the stairs' foot and Weegli died. Leg 14 seq 0 is now the crew-guard
    hold at the foot, done when data 1 reads 8 or more, and it stands before Weegli's gossip row; every other step and unit row
    of the plan is untouched, and the migration is idempotent."""
    if not os.path.exists(ZF_FOOT_GUARD_SQL):
        return [f'{os.path.basename(ZF_FOOT_GUARD_SQL)} is missing']
    problems = []
    text = open(ZF_FOOT_GUARD_SQL, encoding='utf-8').read()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the foot crew-guard migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != {ZF_FOOT_GUARD}:
        problems.append(f'the foot crew-guard migration writes rows {sorted(touched)}, not {list(ZF_FOOT_GUARD)}')
    rows, units = zf_final_plan()
    was_rows, was_units = zf_final_plan(skip='foot_crew_guard')
    row = rows.get(ZF_FOOT_GUARD)
    if row is None:
        return problems + [f'leg {ZF_FOOT_GUARD[0]} seq {ZF_FOOT_GUARD[1]} is missing from the final plan']
    got = {
        'kind': str(row['kind']), 'entry': float(row['entry']),
        'x': float(row['x']), 'y': float(row['y']), 'z': float(row['z']),
        'radius': float(row['radius']), 'item': float(row['item']), 'param': float(row['param']),
        'flags': float(row['flags']), 'timeout_s': float(row['timeout_s']),
        'entries': str(row['entries']), 'comment': str(row['comment']),
    }
    want = {
        'kind': 'hold', 'entry': 1.0,
        'x': ZF_FOOT_GUARD_SPOT[0], 'y': ZF_FOOT_GUARD_SPOT[1], 'z': ZF_FOOT_GUARD_SPOT[2],
        'radius': 30.0, 'item': float(ZF_KEY_NPC), 'param': 8.0,
        'flags': float(ZF_DONE_DATA | ZF_AT_LEAST | ZF_CREW_GUARD_FLAG), 'timeout_s': 600.0,
        'entries': ZF_FOOT_GUARD_ENTRIES,
        'comment': "crew-guard hold at the stairs' foot until data 1 reads 8: the crew and Weegli fight the last phase here "
                   "(zf-stairs2-0040: the party rested at the ramp head and Weegli died)",
    }
    if got != want:
        problems.append(f'leg 14 seq 0 is not the foot crew-guard hold: {got}')
    if zf_xyz(row) != ZF_FOOT_GUARD_SPOT:
        problems.append(f'leg 14 seq 0 stands at {zf_xyz(row)}, not on leg 15 seq 1\'s point {ZF_FOOT_GUARD_SPOT}')
    if ({k: v for k, v in rows.items() if k != ZF_FOOT_GUARD} != {k: v for k, v in was_rows.items() if k != ZF_FOOT_GUARD}
            or units != was_units):
        problems.append('the migration changes a step or unit row besides leg 14 seq 0')
    guarded = sorted(k for k, r in rows.items() if int(r['flags']) & ZF_CREW_GUARD_FLAG)
    if guarded != [(12, 17), (13, 0), ZF_FOOT_GUARD]:
        problems.append(f'the crew-guard rows are {guarded}, not the two ramp holds and the foot hold')
    for key in guarded:
        if int(rows[key]['item']) != ZF_KEY_NPC:
            problems.append(f'leg {key[0]} seq {key[1]} names key NPC {rows[key]["item"]}, not Weegli {ZF_KEY_NPC}')
    gossip = sorted(k for k, r in rows.items() if r['kind'] == 'gossip' and int(r['entry']) == ZF_KEY_NPC)
    if gossip != [(15, 2)]:
        problems.append(f'Weegli\'s gossip rows are {gossip}, not leg 15 seq 2')
    elif max(guarded) >= gossip[0]:
        problems.append(f'the crew-guard row {max(guarded)} does not stand before the gossip row {gossip[0]}')
    m = re.search(r'(\d+) steps, (\d+) unit rows', text)
    if not m:
        problems.append('the header does not state the plan\'s step and unit-row counts')
    elif (int(m.group(1)), int(m.group(2))) != (len(rows), len(units)):
        problems.append(f'the header says {m.group(1)} steps and {m.group(2)} unit rows, the plan has {len(rows)} and {len(units)}')
    if zf_apply_updates(rows, text) != rows:
        problems.append('the migration is not idempotent: applied again it changes the plan')
    if zf_apply_updates(was_rows, text) != rows:
        problems.append('the migration does not write leg 14 seq 0 as the final plan holds it')
    return problems


# TBF #1094 (round 2): the gnomeregan leg 3 pull group 13. Two level-32 live runs died at the ramp foot: gnome-1083 on the walk
# (step 167) and gnome-1099b on round 1's stand pull of the lower-ramp packs (step 168: the tank ended 68.4 yd away in pull group
# 13's area and the healer died 6 times to pull group 14's 6234 20031984). The map data: the ramp the plan walks (the Arcane
# Nullifier 800334960's lane) runs 12.6-13.3 yd ABOVE the lane of 800301430, and the two floors meet only far EAST at -663 714
# -327, past pull group 14, so a pull or chase from the upper ramp to a lower-floor unit paths ~250 yd east along the balcony and
# back (the 1099b tank path). Cross-floor mobs 18.0-20.8 yd away across a 10-13 yd drop did not join in either run; the 1083
# killers were Agents on the SAME floor, 18.5-21.4 yd from the old stand (-748 697 -317.5), whose pull group 13 row also owns a
# lower-floor 6232 (20033472, 13.2 yd below it: the long path).
# The round-2 rows: one walk to a stand 25 yd short of pull group 13, then its three balcony 6212 only; pull group 14 is unchanged.
GN_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_09_06_tortoisebots_plan_gnomeregan_ramp_packs.sql')
GN_PINS = os.path.join(ROOT, 'data', 'plans', 'gnomeregan-clearance-pins.tsv')
GN_G7_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_09_07_tortoisebots_plan_gnomeregan_group7_side_packs.sql')
GN_G7_SIDE_YD = 41.0            # the hunter backed off to 43 yd; 20030128 stands 40.0 yd from the stand
GN_SIDE_PACKS_FALLBACK = os.path.join(ROOT, 'sql', 'world',
                                      '2026_12_10_07_tortoisebots_plan_gnomeregan_side_packs_fallback.sql')
GN_FALLBACK_NOTE = ' (plain pull when the stand cannot see it: gnome-full-1517)'
GN_G7_BEFORE = {20030335: 23.9, 20033459: 24.8, 20033497: 36.1, 20030128: 40.0}   # the four hits the rule must find
GN_SAME_FLOOR_REACH_YD = 22.0   # a pack wakes at ~20 yd and these Agents have a level over a level-32 party (gnome-1083: 18.5)
GN_CROSS_FLOOR_REACH_YD = 17.5  # gnome-1083 and gnome-1099b: 18.0-20.8 yd across a 10-13 yd drop never joined
GN_FLOOR_GAP_YD = 8.0           # plan_clearance's storey height
GN_OWN_YD = 0.6                 # a unit row owns the spawn it stands on this close (the plan check's one-to-one match)
GN_LANE = 800334960             # the lane of the walk's own ramp, the Arcane Nullifier's waypoint path
GN_STAND_FLAG = 8192            # the existing stand pull flag (no new bit is used)
GN_G7_FLAG = GN_STAND_FLAG | 16777216   # + the existing kPlanFlagStandPullNoWalk: a fallback pauses and names the unit (round 3)
GN_FLOOR_FROM_SEQ = 49          # the round's own rows: seq 48's pack stands 9.0 yd down this ramp's continuous slope (live-clean)


def gn_apply_fix(rows, units, text):
    """(steps {(leg, seq): row}, units [row]) of gnomeregan after the fix migration: its `leg = 3 AND seq >= 45` DELETEs, its
    INSERTs and its `seq IN (...) AND flags = <old>` UPDATE, applied like the db does. A model of the generic final_plan overlay
    (TBF #1098) until that lands."""
    rows = {k: dict(v) for k, v in rows.items()}
    units = [dict(u) for u in units]
    for m in re.finditer(r"DELETE FROM `(ai_dungeon_step|ai_dungeon_step_unit)` WHERE `plan` = 'gnomeregan' "
                         r"AND `leg` = (\d+) AND `seq` >= (\d+);", text):
        leg, seq = int(m.group(2)), int(m.group(3))
        if m.group(1) == 'ai_dungeon_step':
            rows = {k: v for k, v in rows.items() if not (k[0] == leg and k[1] >= seq)}
        else:
            units = [u for u in units if not (int(u['leg']) == leg and int(u['seq']) >= seq)]
    for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `flags` = (\d+),\s*`comment` = CONCAT\(`comment`, '([^']*)'\)\s+"
                         r"WHERE `plan` = 'gnomeregan' AND `leg` = (\d+) AND `seq` IN \(([\d, ]+)\) AND `flags` = (\d+);",
                         text):
        flags, suffix, leg, was = int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(5))
        for seq in (int(s) for s in m.group(4).split(',')):
            row = rows.get((leg, seq))
            if row is not None and int(row['flags']) == was:
                row['flags'], row['comment'] = str(flags), row['comment'] + suffix
    table = P.parse_sql(text)
    for s in table.get('ai_dungeon_step', (None, []))[1]:
        rows[(int(s['leg']), int(s['seq']))] = dict(s)
    units += [dict(u) for u in table.get('ai_dungeon_step_unit', (None, []))[1]]
    return rows, units


def gn_base_plan():
    """(steps, units) of the shipped gnomeregan plan file."""
    path = shipped()['gnomeregan'][0]
    table = read_plan(path)
    return ({(int(s['leg']), int(s['seq'])): s for s in table['ai_dungeon_step'][1]},
            list(table['ai_dungeon_step_unit'][1]))


def gn_final_plan(skip=()):
    """(steps, units) of gnomeregan as the db holds it after the plan file and every gnomeregan migration in forever/sql/world,
    applied in file-name order with `gn_apply_fix`. `skip` leaves files out (a basename or a full path), so a test can ask for the
    plan before its own file. A model of the generic final_plan overlay (TBF #1098) until that lands."""
    path = shipped()['gnomeregan'][0]
    rows, units = gn_base_plan()
    for f in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*_tortoisebots_plan_gnomeregan*.sql'))):
        if f == path or os.path.basename(f) in skip or f in skip:
            continue
        rows, units = gn_apply_fix(rows, units, open(f, encoding='utf-8').read())
    return rows, units


def gn_owners(rows, units, spawns):
    """{guid: (leg, seq)}: in plan order the first pull or boss row with a unit row of the spawn's entry standing on it."""
    by_row = {}
    for u in units:
        by_row.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    owners = {}
    for q in sorted(rows):
        if rows[q]['kind'] not in ('pull', 'boss'):
            continue
        for u in by_row.get(q, []):
            for s in spawns:
                if s['guid'] in owners or s['entry'] != int(u['entry']):
                    continue
                if math.dist((float(u['x']), float(u['y']), float(u['z'])), (s['x'], s['y'], s['z'])) <= GN_OWN_YD:
                    owners[s['guid']] = q
    return owners


def gn_seg_near(p, a, b):
    """(the exact 3D distance, the closest point) from point `p` to the segment `a`-`b`."""
    ab = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
    den = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]
    t = 0.0 if den == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * ab[0] + (p[1] - a[1]) * ab[1] + (p[2] - a[2]) * ab[2]) / den))
    near = (a[0] + t * ab[0], a[1] + t * ab[1], a[2] + t * ab[2])
    return math.dist(p, near), near


def gn_group_rows(rows):
    """((3, 44), (3, 46)): the plan's `pull group 12;` and `pull group 13;` rows, (None, None) when either is not single."""
    order = sorted(rows)
    firsts = [q for q in order if rows[q]['comment'].startswith('pull group 12;')]
    lasts = [q for q in order if rows[q]['comment'].startswith('pull group 13;')]
    if len(firsts) != 1 or len(lasts) != 1:
        return None, None
    return firsts[0], lasts[0]


def gn_walk_poly(rows, q, prev):
    """The party's way to a leg 3 walk row `q`: the previous move row's point, the GN_LANE nodes 6-10 whose y lies strictly
    between the two rows' y (ordered along the walk: the lane is the walkable line), then the row's point."""
    r, was = rows[q], rows[prev]
    start = (float(was['x']), float(was['y']), float(was['z']))
    end = (float(r['x']), float(r['y']), float(r['z']))
    _spawns, paths = P.read_spawns(90)
    nodes = [n for n in paths.get(GN_LANE, ())[5:10] if min(start[1], end[1]) < n[1] < max(start[1], end[1])]
    nodes.sort(key=lambda n: n[1], reverse=end[1] < start[1])
    return [start] + nodes + [end]


def gn_reach_limit(what, gap):
    """The distance a walk or a stand must keep from a living spawn: the same-floor reach within a storey (GN_FLOOR_GAP_YD), the
    cross-floor reach across it, and the same-floor reach for a stand on any floor."""
    if what == 'stand':
        return GN_SAME_FLOOR_REACH_YD
    return GN_SAME_FLOOR_REACH_YD if gap <= GN_FLOOR_GAP_YD else GN_CROSS_FLOOR_REACH_YD


def gn_walk_reach(rows, units):
    """[(row, 'walk'|'stand', guid, entry, d_yd, gap_yd)] for every living spawn at every leg 3 `move` row between the plan's
    `pull group 12;` and `pull group 13;` rows. 'walk' is the exact 3D point-to-polyline distance (gn_walk_poly) with the height
    gap at the closest point; 'stand' is the 3D distance from the last walk row's point (the walk's end) and its spawn's height
    gap. A spawn is dead from the first pull or boss row that owns it on; the row after the walk is judged with the rest."""
    first, last = gn_group_rows(rows)
    if first is None:
        return []
    spawns, _paths = P.read_spawns(90)
    spawns = [s for s in spawns if s['guid'] < 25000000 and not s['path']]
    owners = gn_owners(rows, units, spawns)
    order = sorted(rows)
    walks = [q for q in order if first < q < last and rows[q]['kind'] == 'move']
    found = []
    for q in walks:
        prev = [k for k in order if k < q and rows[k]['kind'] == 'move']
        if not prev:
            continue
        poly = gn_walk_poly(rows, q, prev[-1])
        for s in spawns:
            o = owners.get(s['guid'])
            if o is not None and o <= q:
                continue
            p = (s['x'], s['y'], s['z'])
            d, near = min((gn_seg_near(p, a, b) for a, b in zip(poly, poly[1:])), key=lambda x: x[0])
            found.append((q, 'walk', s['guid'], s['entry'], d, abs(near[2] - s['z'])))
    if walks:
        q = walks[-1]
        end = (float(rows[q]['x']), float(rows[q]['y']), float(rows[q]['z']))
        for s in spawns:
            o = owners.get(s['guid'])
            if o is not None and o <= q:
                continue
            found.append((q, 'stand', s['guid'], s['entry'], math.dist(end, (s['x'], s['y'], s['z'])),
                          abs(end[2] - s['z'])))
    return found


def gn_ramp_problems(rows, units):
    """One problem per gn_walk_reach finding that breaks a reach: a walk inside the same-floor (22 yd) or the cross-floor
    (17.5 yd) reach, and the stand inside 22 yd of any living spawn on any floor."""
    if gn_group_rows(rows) == (None, None):
        return ['the plan has no single `pull group 12;` and `pull group 13;` row']
    problems = []
    for q, what, guid, entry, d, gap in gn_walk_reach(rows, units):
        want = gn_reach_limit(what, gap)
        if d < want:
            problems.append(f'leg {q[0]} seq {q[1]} {what}: living {entry} {guid} at {d:.1f} yd, {gap:.1f} yd off its floor '
                            f'(want {want:g} or more)')
    return problems


def gn_floor_findings(rows, units, from_seq=None):
    """[(row, move row, idx, entry, guid, gap_yd)]: every unit row of a leg 3 stand pull (flag GN_STAND_FLAG) from `from_seq`
    (GN_FLOOR_FROM_SEQ by default) on that stands more than GN_FLOOR_GAP_YD above or below the move row before its pull. A unit on
    another storey is a mob pulled up or down a floor: the shipped row's 6232 20033472 stands 13.2 yd below its stand and could only
    be reached ~250 yd round the balcony."""
    from_seq = GN_FLOOR_FROM_SEQ if from_seq is None else from_seq
    spawns, _paths = P.read_spawns(90)
    spawns = [s for s in spawns if s['guid'] < 25000000 and not s['path']]
    order = sorted(rows)
    found = []
    for q in order:
        r = rows[q]
        if q[0] != 3 or q[1] < from_seq or r['kind'] != 'pull' or int(r['flags']) != GN_STAND_FLAG:
            continue
        prev = [k for k in order if k < q and rows[k]['kind'] == 'move']
        if not prev:
            continue
        pz = float(rows[prev[-1]]['z'])
        for u in units:
            if (int(u['leg']), int(u['seq'])) != q or abs(float(u['z']) - pz) <= GN_FLOOR_GAP_YD:
                continue
            at = (float(u['x']), float(u['y']), float(u['z']))
            guid = next((s['guid'] for s in spawns if s['entry'] == int(u['entry'])
                         and math.dist((s['x'], s['y'], s['z']), at) <= GN_OWN_YD), None)
            found.append((q, prev[-1], int(u['idx']), int(u['entry']), guid, abs(float(u['z']) - pz)))
    return found


def gn_floor_problems(rows, units):
    """The gn_floor_findings as problem lines."""
    return [f'leg {q[0]} seq {q[1]} unit {idx} ({entry} {guid}): {gap:.1f} yd from its move row {prev[1]} '
            f'(want {GN_FLOOR_GAP_YD:g} or less)' for q, prev, idx, entry, guid, gap in gn_floor_findings(rows, units)]


def test_gnomeregan_ramp_walk_clear_1094():
    """TBF #1094 (round 2): the leg 3 rows walk to a stand 25 yd short of pull group 13 and pull its three balcony 6212 only, so no
    living spawn is inside the same-floor reach (22 yd) or the cross-floor reach (17.5 yd) of the walk, and none is within 22 yd 3D
    of the stand. Before the migration the rules find the three same-floor Agents around the old 18.5 yd stand and the lower-floor
    6232 of the shipped pull group 13 row; after the whole overlay (#1099 and TBF #1133) the nearest living spawn is still the lower
    ramp's 20033498 across a storey. The migration is idempotent, writes leg 3 from seq 45 only, and #1133's renumbering leaves 52
    rows (180 steps) where it owns exactly the three Agents at seq 50; plan_clearance finds no error naming seq 49, 50 or 51 once the
    plan's pins file holds the stand's random mover 20033498."""
    rows, units = gn_base_plan()
    problems = []
    if gn_group_rows(rows) != ((3, 44), (3, 46)):
        problems.append(f'the shipped leg 3 pull group 12/13 rows are {gn_group_rows(rows)}, not (3, 44) and (3, 46)')
    # the rules bite on the plan as shipped: the three Agents 18.5-21.4 yd from the old stand, same floor, and the lower-floor
    # 6232 13.2 yd below the shipped pull group 13 row's stand
    want_before = {(3, 45, 'walk', 20031985, 18.5), (3, 45, 'walk', 20030336, 20.8), (3, 45, 'walk', 20030131, 21.4),
                   (3, 45, 'stand', 20031985, 18.5), (3, 45, 'stand', 20030336, 20.8), (3, 45, 'stand', 20030131, 21.4)}
    got_before = {(q[0], q[1], what, guid, round(d, 1)) for q, what, guid, entry, d, gap in gn_walk_reach(rows, units)
                  if d < gn_reach_limit(what, gap)}
    before = gn_ramp_problems(rows, units)
    if len(before) != len(want_before) or got_before != want_before:
        problems.append(f'the walk/stand rules do not find the three same-floor Agents at the old 18.5 yd stand: {before}')
    floor_before = [(q[1], guid, round(gap, 1)) for q, prev, idx, entry, guid, gap
                    in gn_floor_findings(rows, units, from_seq=45)]
    if floor_before != [(46, 20033472, 13.2)]:
        problems.append(f'the floor rule does not find the lower-floor 6232 of the shipped pull group 13 row: {floor_before}')
    if not os.path.exists(GN_FIX):
        return problems + [f'{os.path.basename(GN_FIX)} is missing']
    text = open(GN_FIX, encoding='utf-8').read()
    # #1099's own file applied to the shipped plan: the migration's text and its idempotency stay this test's subject
    after_rows, after_units = gn_apply_fix(rows, units, text)
    # the plan the db ends with: the shipped file, #1099's file and TBF #1133's
    final_rows, final_units = gn_final_plan()
    problems += gn_ramp_problems(final_rows, final_units)
    problems += gn_floor_problems(final_rows, final_units)
    # the fixed rows are narrow, not empty: the nearest living spawn on the walk is still the lower ramp's 20033498, 17.97 yd away
    # across a 10.8 yd drop, and the stand's nearest is the lower-floor 6234 20031988 at 24.3 yd
    reach = gn_walk_reach(final_rows, final_units)
    near_walk = min((f for f in reach if f[1] == 'walk'), key=lambda f: f[4], default=None)
    near_stand = min((f for f in reach if f[1] == 'stand'), key=lambda f: f[4], default=None)
    if near_walk is None or near_walk[2] != 20033498 or abs(near_walk[4] - 17.97) > 0.05 or abs(near_walk[5] - 10.8) > 0.05:
        problems.append(f'the fixed walk is not 17.97 yd (gap 10.8) from the lower ramp\'s 20033498: {near_walk}')
    if near_stand is None or near_stand[2] != 20031988 or abs(near_stand[4] - 24.3) > 0.05:
        problems.append(f'the fixed stand is not 24.3 yd from the lower-floor 20031988: {near_stand}')
    # the migration: idempotent, leg 3 from seq 45 only, the shipped row counts, pull group 14 untouched
    again_rows, again_units = gn_apply_fix(after_rows, after_units, text)
    if again_rows != after_rows or sorted(map(str, again_units)) != sorted(map(str, after_units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    legs = set(re.findall(r"`leg` = (\d+)", text)) | set(re.findall(r"^\('gnomeregan', (\d+),", text, re.M))
    if legs != {'3'}:
        problems.append(f'the migration writes legs {sorted(legs)}, not leg 3 only')
    if not re.search(r"DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` >= 45;.*?"
                     r"DELETE FROM `ai_dungeon_step` WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` >= 45;.*?"
                     r"INSERT INTO `ai_dungeon_step`", text, re.S):
        problems.append('the migration does not delete leg 3 rows from seq 45 (children first) before inserting them')
    table = P.parse_sql(text)
    for t in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
        bad = [r for r in table.get(t, (None, []))[1] if int(r['leg']) != 3 or int(r['seq']) < 45]
        if bad:
            problems.append(f'the migration inserts {len(bad)} {t} rows outside leg 3 seq 45 and up')
    if len([k for k in final_rows if k[0] == 3]) != 52:
        problems.append(f'leg 3 has {len([k for k in final_rows if k[0] == 3])} rows, not 52')
    if len(final_rows) != 180:
        problems.append(f'the plan has {len(final_rows)} rows, not 180')
    spawns, _paths = P.read_spawns(90)
    spawns = [s for s in spawns if s['guid'] < 25000000 and not s['path']]
    owners = gn_owners(final_rows, final_units, spawns)
    own13 = {g for g, o in owners.items() if o == (3, 50)}
    if own13 != {20031985, 20030131, 20030336}:
        problems.append(f'leg 3 seq 50 owns {sorted(own13)}, not its three balcony 6212')
    row = final_rows.get((3, 50))
    if row is None or row['kind'] != 'pull' or int(row['flags']) != GN_STAND_FLAG or row['entries'] != '6212':
        problems.append(f'leg 3 seq 50 is not a {GN_STAND_FLAG} stand pull of the 6212 only')
    if final_rows.get((3, 49), {}).get('kind') != 'move':
        problems.append('leg 3 seq 49 is not the walk/stand row before the pull')
    without_seq = lambda d: {k: v for k, v in d.items() if k != 'seq'}
    if (3, 51) not in final_rows or without_seq(final_rows[(3, 51)]) != without_seq(rows[(3, 47)]):
        problems.append('leg 3 seq 51 is not the shipped pull group 14 row')
    was_u = sorted((u for u in units if (int(u['leg']), int(u['seq'])) == (3, 47)), key=lambda u: int(u['idx']))
    now_u = sorted((u for u in final_units if (int(u['leg']), int(u['seq'])) == (3, 51)), key=lambda u: int(u['idx']))
    if [without_seq(u) for u in was_u] != [without_seq(u) for u in now_u]:
        problems.append('leg 3 seq 51 does not keep its unit rows')
    # plan_clearance on the changed rows: no error naming seq 49, 50 or 51. The one finding left is the stand 24.7 yd from the
    # random mover 20033498 on the plan's own storey 7.6 yd below: it never joined at 18.0-20.8 yd in two live runs, and no
    # point on the lane segment clears both it and 20031985 at 25 yd, so it is pinned in the plan's pins file; a stale pin fails.
    if not os.path.exists(GN_PINS):
        problems.append(f'{os.path.basename(GN_PINS)} is missing')
    else:
        pins = PC.load_pins(GN_PINS)
        want_pins = {(3, 49, 'pack', 20033498), (3, 33, 'lane', 800301440), (3, 34, 'join', 20031986),
                     (3, 34, 'join', 20033457)}
        if set(pins) != want_pins:
            problems.append(f'the pins file holds {sorted(pins)}, not the plan\'s four pins')
        unwaived, _warnings = PC.clearance(final_rows, final_units, 90, scope=PC.scope_rows((3, 48, 51)))
        if not any(re.search(r'\bseq 49 stand\b', e) and '20033498' in e for e in unwaived):
            problems.append('the pin for 20033498 is stale: the stand finding is gone without it (delete the line)')
        errors, warnings_out = PC.clearance(final_rows, final_units, 90, scope=PC.scope_rows((3, 48, 51)), waive=pins)
        for e in errors:
            if re.search(r'\bseq (49|50|51)\b', e):
                problems.append('plan_clearance: ' + e)
        # printed, not enforced (the helper's contract): the walk and stand lie on lane 800334960, the ramp the plan has always
        # walked (the shipped plan warns 0.0-0.1 yd on it), and the party must walk that floor
        PC.print_warnings(warnings_out)
    return problems


# TBF #1133: the gnome-1099c live run (2026-12-08, level 32) at step 155 (pull group 7, the leg's first wall pull) had the hunter
# 43 yd east of the stand (a ranged back-off from the pack coming up from the west) and the fight moved east: the hunter and the rogue
# died to 6234 at -696.8 545.1 / -695.2 545.5, the priest to 6212 at -673.9 539.7, the tank to 6234 at -663.0 531.7 (gnome-1083's
# mage died at -669.5 533.4 to a 6212). Those spots are two packs no row of the plan owned, on the sloped floor 4-13 yd below the
# approach (plan_clearance missed them: it judges on one storey, z within 8 yd). Two stand pulls from the group-7 approach point take
# them before the wall, with a walk back to the stand after the south pull, and every old leg 3 row from seq 29 on moves four seqs down.
def gn_g7_side_hits(rows, units):
    """(the `pull group 7;` row, its stand row, [(guid, entry, yd)]): every spawn still alive at that row and not owned by it that
    stands closer than GN_G7_SIDE_YD (41) to the row's stand (the move row right before it). A spawn is dead at rows after the first
    pull or boss row with a unit row of its entry on it (gn_owners)."""
    order = sorted(rows)
    tags = [q for q in order if q[0] == 3 and str(rows[q]['comment']).startswith('pull group 7;')]
    if len(tags) != 1:
        return None, None, []
    q = tags[0]
    prev = [k for k in order if k < q and rows[k]['kind'] == 'move']
    if not prev:
        return q, None, []
    stand = (float(rows[prev[-1]]['x']), float(rows[prev[-1]]['y']), float(rows[prev[-1]]['z']))
    spawns, _paths = P.read_spawns(90)
    spawns = [s for s in spawns if s['guid'] < 25000000 and not s['path']]
    owners = gn_owners(rows, units, spawns)
    hits = []
    for s in spawns:
        o = owners.get(s['guid'])
        if o == q or (o is not None and o < q):   # the row's own pack, or dead at this row
            continue
        d = math.dist(stand, (s['x'], s['y'], s['z']))
        if d < GN_G7_SIDE_YD:
            hits.append((s['guid'], s['entry'], d))
    return q, prev[-1], hits


def test_gnomeregan_group7_side_packs_1133():
    """TBF #1133: the two packs beside pull group 7's stand are pulled from the group-7 approach point before the wall. The rule:
    at the `pull group 7;` row every spawn alive and not owned by it stands 41 yd or more from its stand (the hunter backed off to
    43 yd; 20030128 stands 40.0). Before the migration the rule finds exactly the four guid/distance hits of the live runs; after it
    the nearest spawn left is 6232 20030254 at 42.7 yd. Seq 29 and 31 are 16785408 stand pulls (8192 + the existing 16777216
    StandPullNoWalk, so a fallback pauses and names the unit instead of plain-pulling; the later side-packs fallback migration turns
    them into plain 8192 pulls, so this reads them before its file); both are held from the seq 28 point (round 3:
    a stand 5 yd toward the south pack stood 18.4 yd from lane 800301430, inside its aggro; seq 28's point is 23.7 yd), each owns its
    two spawns, and seq 32 walks back to that stand so a resume after a pause does not leave the party on the pack's point for the
    7849 walk. Every old leg 3 row from seq 29 on moves to seq + 4 unchanged; the plan grows by four rows; the migration is
    idempotent, writes leg 3 seq 29 and up only, and plan_clearance finds no error naming seq 28-34 on the final plan."""
    problems = []
    before_rows, before_units = gn_final_plan(skip=(os.path.basename(GN_G7_FIX),))
    q, stand, hits = gn_g7_side_hits(before_rows, before_units)
    if q is None or stand != (3, 32):
        problems.append(f'the plan has no single `pull group 7;` row with a stand row before it ({q}, {stand})')
    got = {guid: round(d, 1) for guid, entry, d in hits}
    if got != GN_G7_BEFORE:
        problems.append(f'the rule does not find the two side packs at the group 7 stand: {sorted(got.items())}')
    if not os.path.exists(GN_G7_FIX):
        return problems + [f'{os.path.basename(GN_G7_FIX)} is missing']
    text = open(GN_G7_FIX, encoding='utf-8').read()
    after_rows, after_units = gn_final_plan()
    # this migration's own output: every gnomeregan migration but the later side-packs fallback file
    pre_fallback_rows, pre_fallback_units = gn_final_plan(skip=(os.path.basename(GN_SIDE_PACKS_FALLBACK),))
    q, stand, hits = gn_g7_side_hits(after_rows, after_units)
    if q is None or stand is None:
        return problems + ['the final plan has no `pull group 7;` row with a stand row before it']
    for guid, entry, d in hits:
        problems.append(f'{q[0]} seq {q[1]}: living {entry} {guid} at {d:.1f} yd from the stand (want {GN_G7_SIDE_YD:g} or more)')
    if hits:
        problems.append('the fix left %d spawn(s) inside %g yd of the group 7 stand' % (len(hits), GN_G7_SIDE_YD))
    # the two new rows: 16785408 (8192 + StandPullNoWalk) pulls, each owning its own two spawns; both are held from the seq 28 point
    # (round 3: a stand 5 yd toward the south pack stood 18.4 yd from lane 800301430, inside its aggro range). The flag is read before
    # the side-packs fallback file, which is a later migration of the same two rows
    g7_point = (-690.000, 526.000, -276.400)
    for seq in (29, 31):
        row = pre_fallback_rows.get((3, seq))
        if row is None or row['kind'] != 'pull' or int(row['flags']) != GN_G7_FLAG:
            problems.append(f'leg 3 seq {seq} is not a {GN_G7_FLAG} stand pull')
        pre = after_rows.get((3, seq - 1))
        if pre is None or pre['kind'] != 'move' or max(abs(float(pre[c]) - v) for c, v in zip('xyz', g7_point)) > 0.001:
            problems.append(f'leg 3 seq {seq} has no move row right before it at {" ".join("%.3f" % v for v in g7_point)}')
    # seq 32 walks back to the stand: a paused fallback resumes on the south pack's point, and the next row is the 7849 approach
    # whose line passes pull group 7's pack
    back = after_rows.get((3, 32))
    if back is None or back['kind'] != 'move' or max(abs(float(back[c]) - v) for c, v in zip('xyz', g7_point)) > 0.001:
        problems.append(f'leg 3 seq 32 is not a move back to the stand at {" ".join("%.3f" % v for v in g7_point)}')
    all_spawns, _paths = P.read_spawns(90)
    spawns = [s for s in all_spawns if s['guid'] < 25000000 and not s['path']]
    owners = gn_owners(after_rows, after_units, spawns)
    own29 = {g for g, o in owners.items() if o == (3, 29)}
    own31 = {g for g, o in owners.items() if o == (3, 31)}
    if own29 != {20030128, 20033497}:
        problems.append(f'leg 3 seq 29 owns {sorted(own29)}, not the east pack')
    if own31 != {20030335, 20033459}:
        problems.append(f'leg 3 seq 31 owns {sorted(own31)}, not the south pack')
    # the nearest living spawn the fix leaves at the stand is the 6232 20030254 at 42.7 yd (a stand moved closer fails here)
    stand_pt = tuple(float(after_rows[stand][c]) for c in 'xyz')
    live = sorted((math.dist(stand_pt, (s['x'], s['y'], s['z'])), s['guid']) for s in spawns
                  if owners.get(s['guid']) != q and not (owners.get(s['guid']) is not None and owners[s['guid']] < q))
    if not live or live[0][1] != 20030254 or abs(live[0][0] - 42.7) > 0.05:
        problems.append(f'the nearest living spawn left of the group 7 stand is not 6232 20030254 at 42.7 yd: {live[:3]}')
    # round 3 of the review: the stand stays at the seq 28 point; from it the south pack stands 30.3/34.5 yd away (3D) and no spawn
    # of any kind is inside 20 yd, so the stand is not walked into a lane's aggro range
    south = {20030335, 20033459}
    south_d = {s['guid']: math.dist(g7_point, (s['x'], s['y'], s['z'])) for s in all_spawns if s['guid'] in south}
    if set(south_d) != south or not all(28.0 <= d <= 36.0 for d in south_d.values()):
        problems.append(f'the south pack does not stand 28-36 yd from the seq 28 stand: {south_d}')
    near = sorted((round(math.dist(g7_point, (s['x'], s['y'], s['z'])), 1), s['guid']) for s in all_spawns
                  if s['guid'] < 25000000 and math.dist(g7_point, (s['x'], s['y'], s['z'])) < 20.0)
    if near:
        problems.append(f'spawn(s) within 20 yd 3D of the seq 28 stand: {near}')
    # the renumbering: every old leg 3 row from seq 29 on is the new row at seq + 4, byte for byte apart from the seq
    without_seq = lambda d: {k: v for k, v in d.items() if k != 'seq'}
    for (leg, seq) in sorted(before_rows):
        if leg != 3 or seq < 29:
            continue
        new = after_rows.get((3, seq + 4))
        if new is None or without_seq(new) != without_seq(before_rows[(leg, seq)]):
            problems.append(f'leg 3 seq {seq} is not the old row at seq {seq + 4}')
    for u in before_units:
        if int(u['leg']) != 3 or int(u['seq']) < 29:
            continue
        new = next((v for v in after_units if (int(v['leg']), int(v['seq']), int(v['idx']))
                    == (3, int(u['seq']) + 4, int(u['idx']))), None)
        if new is None or without_seq(new) != without_seq(u):
            problems.append(f'leg 3 seq {u["seq"]} unit {u["idx"]} is not the old unit at seq {int(u["seq"]) + 4}')
    if len([k for k in after_rows if k[0] == 3]) != len([k for k in before_rows if k[0] == 3]) + 4:
        problems.append('leg 3 did not grow by four rows')
    if len(after_rows) != len(before_rows) + 4:
        problems.append('the plan did not grow by four steps')
    # the migration: idempotent, leg 3 seq 29 and up only. Its own output is read before the side-packs fallback file, which changes
    # the two rows again (flags and comment), so applying this file to the final plan would not be a second run of it
    again_rows, again_units = gn_apply_fix(pre_fallback_rows, pre_fallback_units, text)
    if again_rows != pre_fallback_rows or sorted(map(str, again_units)) != sorted(map(str, pre_fallback_units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    legs = set(re.findall(r"`leg` = (\d+)", text)) | set(re.findall(r"^\('gnomeregan', (\d+),", text, re.M))
    if legs != {'3'}:
        problems.append(f'the migration writes legs {sorted(legs)}, not leg 3 only')
    if not re.search(r"DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` >= 29;.*?"
                     r"DELETE FROM `ai_dungeon_step` WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` >= 29;.*?"
                     r"INSERT INTO `ai_dungeon_step`", text, re.S):
        problems.append('the migration does not delete leg 3 rows from seq 29 (children first) before inserting them')
    table = P.parse_sql(text)
    for t in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
        bad = [r for r in table.get(t, (None, []))[1] if int(r['leg']) != 3 or int(r['seq']) < 29]
        if bad:
            problems.append(f'the migration inserts {len(bad)} {t} rows outside leg 3 seq 29 and up')
    # plan_clearance on the changed rows: no error naming seq 28-34 (the pins file holds the accepted findings)
    if not os.path.exists(GN_PINS):
        problems.append(f'{os.path.basename(GN_PINS)} is missing')
    else:
        errors, warnings_out = PC.clearance(after_rows, after_units, 90, scope=PC.scope_rows((3, 28, 34)),
                                            waive=PC.load_pins(GN_PINS))
        for e in errors:
            if re.search(r'\bseq (28|29|30|31|32|33|34)\b', e):
                problems.append('plan_clearance: ' + e)
        PC.print_warnings(warnings_out)
    return problems


def test_gnomeregan_side_packs_fallback():
    """TBF #1517: the two group 7 side-pack rows fall back to plain pulls when the stand cannot see them. In the gnome-full-1517 run
    (level 34) step 151 (east pack 6234 20030128 + 6212 20033497) and step 153 (south pack 6234 20030335 + 6212 20033459) paused with
    `stand pull: ... cannot be shot from the stand ... out of the 28.5 yd shot or out of sight`, and the `stand-pull-no-los` event
    named 6212 at 19.5 yd: both packs stand 9-19 yd below the seq 28 stand on the slope. The two resumes ran as plain pulls from the
    pack's point and cleared them with no death, and seq 30 and 32 walked back to the stand, so the rows lose the StandPullNoWalk bit.
    The migration is one UPDATE of leg 3 seq 29 and 31 (flags 16785408 -> 8192 and the note appended to the comment, guarded by the
    old flag, so a second run writes nothing); every other step and unit row, and the 180-step count, stay the plan without the file."""
    problems = []
    if not os.path.exists(GN_SIDE_PACKS_FALLBACK):
        return [f'{os.path.basename(GN_SIDE_PACKS_FALLBACK)} is missing']
    text = open(GN_SIDE_PACKS_FALLBACK, encoding='utf-8').read()
    before_rows, before_units = gn_final_plan(skip=(os.path.basename(GN_SIDE_PACKS_FALLBACK),))
    after_rows, after_units = gn_final_plan()
    for seq in (29, 31):
        row = after_rows.get((3, seq))
        if row is None or row['kind'] != 'pull' or int(row['flags']) != GN_STAND_FLAG:
            problems.append(f'leg 3 seq {seq} is not a {GN_STAND_FLAG} stand pull')
        old = before_rows.get((3, seq))
        if old is None or old['kind'] != 'pull' or int(old['flags']) != GN_G7_FLAG:
            problems.append(f'leg 3 seq {seq} is not the {GN_G7_FLAG} stand pull this migration changes')
        elif row is not None and row['comment'] != old['comment'] + GN_FALLBACK_NOTE:
            problems.append(f'leg 3 seq {seq} comment is not the old one plus the fallback note: {row["comment"]!r}')
    if len(after_rows) != 180:
        problems.append(f'the plan has {len(after_rows)} steps, not 180')
    changed = {(3, 29), (3, 31)}
    for key in sorted(set(before_rows) | set(after_rows)):
        if key not in changed and before_rows.get(key) != after_rows.get(key):
            problems.append(f'leg {key[0]} seq {key[1]} changed')
    if sorted(map(str, after_units)) != sorted(map(str, before_units)):
        problems.append('the migration changed the unit rows')
    # idempotent: its `flags = 16785408` guard matches nothing once the two rows are 8192
    again_rows, again_units = gn_apply_fix(after_rows, after_units, text)
    if again_rows != after_rows or sorted(map(str, again_units)) != sorted(map(str, after_units)):
        problems.append('the migration is not idempotent: a second run writes other rows')
    return problems


# TBF #1056: the rfd-2 live run paused three times at leg 2 seq 0 ("stall:partial ... toward 2301.9 933.7 25.6"): the point is 42.5 yd
# under the upper hall's mesh, so every walk to it is a partial path. The migration moves it onto the ground floor mesh.
RFD_LEG2_FIX = os.path.join(ROOT, 'sql', 'world', '2026_12_09_02_tortoisebots_plan_razorfen_downs_leg2_start.sql')
RFD_MESH_POINTS = os.path.join(ROOT, 'data', 'razorfen-downs-mesh-points.tsv')
RFD_OLD_POINT = (2301.880, 933.651, 25.604)
RFD_AGGRO_YD = 20.0            # a mob's aggro reach at the party's level (level 38 against level 37-40)
RFD_CRITTERS = {4076}           # the Roach, a critter that never aggroes
RFD_MESH_MAX_YD = 5.0          # the run refuses a move whose path ends farther than this from its point (off-mesh)


def test_razorfen_downs_leg2_start():
    """TBF #1056: Razorfen Downs leg 2 seq 0 and the pull stands of seq 77 and 97 are on the navmesh. The migration is three idempotent
    UPDATEs of those rows only. Seq 0 moves within 25 yd of the old point onto the ground floor (z within 5 yd of the old z) and stays out
    of the 20 yd aggro reach of every spawn but the next pull's own; the two pull stands keep their x and y and only change z.
    Every move and pull row of the plan is listed in forever/data/razorfen-downs-mesh-points.tsv (the offline probe of map 129's tiles, which are not in the repository) within 5 yd of the mesh, the old point listed nowhere."""
    if not os.path.exists(RFD_LEG2_FIX):
        return [f'{os.path.basename(RFD_LEG2_FIX)} is missing']
    problems = []
    text = open(RFD_LEG2_FIX, encoding='utf-8').read()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the leg 2 start migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    updates = re.findall(r"UPDATE `ai_dungeon_step` SET (.*?)\s+WHERE `plan` = 'razorfen_downs' AND `leg` = (\d+) AND "
                         r"`seq` = (\d+) AND `kind` = '(\w+)';", text, re.S)
    want = [(2, 0, 'move'), (2, 77, 'pull'), (2, 97, 'pull')]
    if [(int(u[1]), int(u[2]), u[3]) for u in updates] != want:
        return problems + [f'the migration must update {want} and nothing else, found {[(int(u[1]), int(u[2]), u[3]) for u in updates]}']
    plan_text = open(os.path.join(ROOT, 'sql', 'world', '2026_11_23_19_tortoisebots_plan_razorfen_downs.sql'), encoding='utf-8').read()
    table = P.parse_sql(plan_text)
    rows = {(int(s['leg']), int(s['seq'])): dict(s) for s in table['ai_dungeon_step'][1]}
    before = {k: zf_xyz(r) for k, r in rows.items()}
    old = rows[(2, 0)]
    if zf_xyz(old) != RFD_OLD_POINT or old['kind'] != 'move':
        problems.append(f'the plan file row leg 2 seq 0 is {zf_xyz(old)}, not the stalled point {RFD_OLD_POINT}')
    for u in updates:
        set_cols = dict(re.findall(r"`(\w+)` = ([-\d.]+)", u[0]))
        if set(set_cols) != {'x', 'y', 'z'}:
            problems.append(f'leg {u[1]} seq {u[2]} sets {sorted(set_cols)} besides the comment, not x, y, z')
        for col, val in set_cols.items():
            rows[(int(u[1]), int(u[2]))][col] = val
    new = zf_xyz(rows[(2, 0)])
    if new == RFD_OLD_POINT:
        problems.append('leg 2 seq 0 still has the off-mesh point (2301.880 933.651 25.604)')
    if math.dist(new[:2], RFD_OLD_POINT[:2]) > 25.0 or abs(new[2] - RFD_OLD_POINT[2]) > 5.0:
        problems.append(f'leg 2 seq 0 {new} moved more than 25 yd (or 5 yd in z) from the old point {RFD_OLD_POINT}')
    # the two pull stands keep their x and y (where the patrol passes; the unit rows are untouched) and only drop or rise to the floor
    for key in ((2, 77), (2, 97)):
        now = zf_xyz(rows[key])
        if now[:2] != before[key][:2] or abs(now[2] - before[key][2]) > 11.0 or now[2] == before[key][2]:
            problems.append(f'leg {key[0]} seq {key[1]} {now} must keep x and y of {before[key]} and change z by at most 11 yd')
    nxt = rows[(2, 1)]
    if nxt['kind'] != 'pull' or math.dist(new, zf_xyz(nxt)) > 30.0:
        problems.append('leg 2 seq 1 is not the pull of group 1 within 30 yd of the new point')
    # no spawn the next pull does not own stands inside a level 38 mob's 20 yd aggro reach of the new point (per spawn: a spawn
    # of the same entry that another group owns is not exempt; the next pull owns the spawns its own unit rows stand on)
    spawns, _paths = P.read_spawns(129)
    units = [u for u in table['ai_dungeon_step_unit'][1] if (int(u['leg']), int(u['seq'])) == (2, 1)]
    owned = lambda s: any(int(u['entry']) == s['entry'] and math.hypot(float(u['x']) - s['x'], float(u['y']) - s['y']) <= 0.6 for u in units)
    near = [s for s in spawns if abs(s['z'] - new[2]) <= 8.0 and math.hypot(s['x'] - new[0], s['y'] - new[1]) < RFD_AGGRO_YD
            and not owned(s) and s['entry'] not in RFD_CRITTERS]
    if near:
        problems.append(f'spawn {near[0]["guid"]} (entry {near[0]["entry"]}) stands under {RFD_AGGRO_YD:.0f} yd from the new point and the next pull does not own it')
    # every move point of the plan is on the mesh (the probe's list is matched by POINT, 0.0015 yd, kind included)
    probe = []
    if not os.path.exists(RFD_MESH_POINTS):
        return problems + ['forever/data/razorfen-downs-mesh-points.tsv is missing']
    for line in open(RFD_MESH_POINTS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        probe.append((kind, (float(x), float(y), float(z)), float(off)))
    close = lambda a, b: all(abs(u - v) <= 0.0015 for u, v in zip(a, b))
    if any(e[0] == 'move' and close(e[1], RFD_OLD_POINT) for e in probe):
        problems.append('the mesh list still lists the old leg 2 seq 0 point')
    missing = []
    for k, r in sorted(rows.items()):
        if r['kind'] not in ('move', 'move_direct', 'pull'):
            continue
        hit = [e for e in probe if e[0] == r['kind'] and close(e[1], zf_xyz(r))]
        if not hit:
            missing.append(k)
        elif max(e[2] for e in hit) > RFD_MESH_MAX_YD:
            problems.append(f'leg {k[0]} seq {k[1]} {zf_xyz(r)} is {max(e[2] for e in hit):.2f} yd off the mesh (over {RFD_MESH_MAX_YD:.0f})')
    if missing:
        problems.append(f'move rows of the plan whose point is not in the mesh list (probe them and add them): {missing[:8]}')
    for key in ((2, 0), (2, 77), (2, 97)):
        mine = [e for e in probe if e[0] == rows[key]['kind'] and close(e[1], zf_xyz(rows[key]))]
        if not mine or max(e[2] for e in mine) > 0.5:
            problems.append(f'leg {key[0]} seq {key[1]} is not on the mesh (over 0.5 yd off it)')
    return problems


RFK_MOUND_UNITS = ((4516, 2111.930, 1550.170, 81.624), (4519, 2106.030, 1551.150, 81.624),
                   (4519, 2100.010, 1539.690, 86.388))
RFK_TERRACE_RAMP = ((2058.850, 1576.510), (2049.600, 1549.070), (2040.350, 1539.500), (2070.440, 1565.580))
RFK_TERRACE_PULL = (4519, 2092.090, 1556.070, 81.277)


def _rfk_terrace_order_errors(steps, units):
    """Razorfen Kraul leg 0 after the terrace migration: the mound (groups 12/13) is one pull walked in from the east, after the
    roogug stretch, and the west terrace (groups 14/15) is the pull right after the four ramp moves. A step 17 that cannot reach
    the mound is what sent both live runs on a 300 yd loop through legs 1-2, 3.5 yd from Aggem Thorncurse's spawn 20087357."""
    errs = []
    leg0 = {k: v for k, v in steps.items() if k[0] == 0}

    def owner_of(entry, x, y, z, tol=0.05):
        return sorted({int(u['seq']) for u in units if int(u['leg']) == 0 and int(u['entry']) == entry
                       and abs(float(u['x']) - x) <= tol and abs(float(u['y']) - y) <= tol
                       and abs(float(u['z']) - z) <= tol})

    mound = set()
    for entry, x, y, z in RFK_MOUND_UNITS:
        got = owner_of(entry, x, y, z)
        if len(got) != 1:
            errs.append(f'the mound unit {entry} at {x:.2f} {y:.2f} is a unit row of {len(got)} rows ({got}), not one')
        mound.update(got)
    mound_seq = next(iter(mound)) if len(mound) == 1 else None
    if len(mound) != 1:
        errs.append(f'the three mound units are owned by {len(mound)} rows ({sorted(mound)}), not one pull row')
    if len(mound) == 1:
        row = leg0.get((0, mound_seq))
        if row is None or row['kind'] != 'pull':
            errs.append(f'the mound units are owned by row {mound_seq}, which is no pull row')
        else:
            east = [q for (l, q), r in leg0.items() if q < mound_seq and r['kind'] == 'move'
                    and math.hypot(float(r['x']) - 2145.340, float(r['y']) - 1537.310) <= 2.0]
            if not east:
                errs.append('the mound pull does not come after a move within 2 yd of 2145.34 1537.31 (the east approach)')
            pair = set(owner_of(4442, 2169.800, 1522.930, 71.291)) | set(owner_of(4442, 2182.080, 1526.040, 71.510))
            if len(pair) != 1:
                errs.append(f'the two 4442 of old row 35 are owned by {sorted(pair)}, not one row')
            elif next(iter(pair)) >= mound_seq:
                errs.append(f'the mound pull (seq {mound_seq}) comes before the 4442 pair row ({next(iter(pair))})')
    terrace = owner_of(*RFK_TERRACE_PULL)
    if len(terrace) != 1:
        errs.append(f'the groups 14/15 row is {terrace}, not one pull row')
    else:
        tseq = terrace[0]
        want = [k for k in range(tseq - 4, tseq)]
        got = []
        for q in want:
            r = leg0.get((0, q))
            got.append((r['kind'], round(float(r['x']), 3), round(float(r['y']), 3)) if r else None)
        expect = [('move', x, y) for x, y in RFK_TERRACE_RAMP]
        if got != expect:
            errs.append(f'the groups 14/15 pull at seq {tseq} does not come right after the four ramp moves: {got}')
    spawns, _paths = P.read_spawns(47)
    aggem = next((s for s in spawns if int(s['guid']) == 20087357), None)
    if aggem is None:
        errs.append('the spawn list has no 20087357 (Aggem Thorncurse)')
    else:
        for (l, q), r in sorted(leg0.items()):
            if r['kind'] not in ('move', 'pull'):
                continue
            if abs(float(r['z']) - float(aggem['z'])) <= 8.0 and \
                    math.hypot(float(r['x']) - float(aggem['x']), float(r['y']) - float(aggem['y'])) < 22.0:
                errs.append(f'leg 0 seq {q} ({r["kind"]}) is within 22 yd of Aggem Thorncurse 20087357')
    return errs


def test_razorfen_kraul_terrace_order():
    """TBF #1045 (round 2): the shipped leg 0 order, after 2026_12_10_04, keeps the mound and terrace pulls apart and off legs 1-2."""
    steps, units = final_plan('razorfen_kraul')
    return _rfk_terrace_order_errors(steps, units)


SFK_DELETED_POOL_GUIDS = {'20018183', '25072732'}   # entry 3872 and 3873 at -185.458 2139.980, deleted by 2026_11_19_61 and _95


def test_shadowfang_keep_no_unit_on_a_deleted_spawn():
    """TBF #1078: ForeverCore's duplicate-boss fix (2026_11_19_61, _95) deleted the Deathsworn Captain pool at -185.458 2139.980
    (spawns 20018183 entry 3872 and 25072732 entry 3873). The map 33 spawn list must not carry those guids, and no unit row of
    the newest shadowfang_keep plan may stand on that spot (leg 6 step 51 stood on it and waited for a mob that is gone)."""
    problems = []
    spawns, _paths = P.read_spawns(33)
    for sp in spawns:
        if str(sp['guid']) in SFK_DELETED_POOL_GUIDS:
            problems.append(f"spawns-map33.tsv still lists deleted spawn {sp['guid']} (entry {sp['entry']})")
    plan_path = shipped()['shadowfang_keep'][0]
    table = P.parse_sql(open(plan_path, encoding='utf-8').read())
    for u in table.get('ai_dungeon_step_unit', (None, []))[1]:
        on_spot = abs(float(u['x']) + 185.458) < 0.01 and abs(float(u['y']) - 2139.980) < 0.01
        if on_spot and int(u['entry']) in (3872, 3873):
            problems.append(f"{os.path.basename(plan_path)}: leg {u['leg']} seq {u['seq']} idx {u['idx']} unit {u['entry']} "
                            f"stands on the deleted pool spot")
    return problems


def test_shadowfang_keep_regenerates_from_applied_input():
    """TBF #1078 (Codex medium): the shipped 2026_12_09_02 file is the tool's output on the applied 2026_11_23_27 file with
    --applied-input (the old gallery fix is already in the applied rows, so PLAN_FIXES is not replayed). The regeneration must
    reproduce the shipped file byte for byte."""
    import subprocess, tempfile
    applied = os.path.join(ROOT, 'sql', 'world', '2026_11_23_27_tortoisebots_plan_shadowfang_keep.sql')
    shipped_path = shipped()['shadowfang_keep'][0]
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, 'sfk.sql')
        run = subprocess.run([sys.executable, os.path.join(HERE, 'plan_rows_forever.py'), '--sql', applied, '--out', out,
                              '--applied-input'], capture_output=True, text=True)
        if run.returncode != 0:
            return [f'plan_rows_forever.py --applied-input failed: {run.stderr.strip()[-300:]}']
        if open(out, encoding='utf-8').read() != open(shipped_path, encoding='utf-8').read():
            return [f'{os.path.basename(shipped_path)} is not the current output of plan_rows_forever.py --applied-input']
    return []


def test_applied_input_is_limited_to_its_plan():
    """TBF #1078 (Codex medium): --applied-input re-anchors an applied migration and prunes its pulls without units, so it is
    only allowed for the plans in APPLIED_INPUT_PLANS. Stratholme Undead keeps its scripted wave pull (leg 4 step 32)."""
    import subprocess, tempfile
    strat = shipped().get('stratholme_undead')
    if strat is None:
        return ['stratholme_undead is not a shipped plan']
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, 'strat.sql')
        run = subprocess.run([sys.executable, os.path.join(HERE, 'plan_rows_forever.py'), '--sql', strat[0], '--out', out,
                              '--applied-input'], capture_output=True, text=True)
        if run.returncode == 0 or 'only for' not in run.stderr:
            return ['--applied-input did not refuse stratholme_undead']
    return []



# ---------------------------------------------------------------------------------------------------- Stratholme undead side (#1017)
# The first live run (dev bb2c6df52, level-60 party of 5) stopped at step 96 of 209: a wipe loop at the street's pack cluster (steps 13-15),
# a 12-unit crowd at step 19, a wipe at the east hall's entry (the pack of old leg 3 row 18 stood in the walk of old leg 1 rows 41-45), and a move
# row (old leg 1 row 61) whose way crossed a 0.4 yd deep liquid. 2026_12_09_00 pulls the street's packs and patrollers and the hall entry's from
# stands, one pack at a time, drops the pool room's detour and snaps every move point. The rules below read the replayed rows against the pinned
# spawn list, its formations and patrol lanes, and the offline navmesh probe (stratholme-undead-*.tsv).
UD_BASE = '2026_12_03_94_tortoisebots_plan_stratholme_undead.sql'
UD_MIG = '2026_12_09_00_tortoisebots_plan_stratholme_undead_live_fix.sql'
UD_MESH = os.path.join(ROOT, 'data', 'stratholme-undead-mesh-points.tsv')
UD_HOPS = os.path.join(ROOT, 'data', 'stratholme-undead-hops.tsv')
UD_FORMATIONS = os.path.join(ROOT, 'data', 'plans', 'formations-map329.tsv')
UD_SHOT = (22.0, 30.0)          # a pack's stand: this far from the pack's nearest unit (outside its aggro, inside the tank's shot)
UD_OTHER_CLEAR = 25.0           # ... and this far from every other living unit
UD_JOIN = 10.5                  # ... and no other living unit this close to the unit the stand shoots first (the call for help)
UD_LANE_CLEAR = 15.0            # ... and this far from the lane of every other living patroller
UD_LANE_WIN = (6.0, 26.0)       # a patroller's stand: its lane this far (inside the 29 yd in-shot range)
UD_JOINER = 16.5                # no hostile unit that no row of the plan pulls (it lives the whole run) within this of a pull's units
_UD_HALL_WHY = ("with the hall's units alive no stand 6-26 yd off the lane keeps its shootable part 16.5 yd off them (the solver finds no mesh cell at any lane "
                "clearance), and pulling them first needs stands 12-20 yd off the patrol lanes, where plan_clearance wants 25 (the lone stationary 10463 20054243 has no "
                "stand 22-29 yd off it and 25 yd off the rest at all while the lanes live): pinned at the nearest pass, open for a live look")
UD_SHOOT_PIN = {                # patroller spawn -> (floor yd, reason): the hall's patrollers whose lane crosses a unit no stand can keep out of the shot
    20053803: (10.9, 'the Rockwing Gargoyle 20053803: its lane passes the stationary 10463 20054243 at 11.0 yd; ' + _UD_HALL_WHY),
    20053799: (6.2, 'the Rockwing Gargoyle 20053799: its lane passes 10463 20054243 at 6.3 yd and the pair 10463 20054253 / 10413 20053931; ' + _UD_HALL_WHY),
    20053801: (0.8, 'the Rockwing Gargoyle 20053801: its lane runs over 10463 20054243 (0.9 yd) and beside the packs of old leg 3 rows 16-18; ' + _UD_HALL_WHY),
    20053805: (1.0, 'the trio 20053805/6/7: its lanes run over 10463 20054243 (1.1 yd); ' + _UD_HALL_WHY),
    20053806: (1.0, 'the trio (see 20053805)'),
    20053807: (1.0, 'the trio (see 20053805)'),
}
UD_CITIZEN = 12.0               # the citizens (10384, 10385; faction 7, in no pull) are kept this far from a stand
UD_CLEAR = {'walk': 15.0, 'stand': 25.0}   # plan_clearance.py: a walk / a stand this far from every living pack and patrol lane in plan order
UD_NEUTRAL = {10384, 10385}
UD_POOL_WET = (3834.93, -3504.80)   # the 0.4 yd deep liquid the live run refused at (level 140.6), on the way to old leg 1 row 61
UD_MESH_MOVE_MAX = 0.5
UD_POOL_GUID = 25000000         # pool alternates share a twin's position


def _ud_replay(files):
    """The stratholme_undead step and unit rows after the given migrations in order: ({(leg, seq): step}, [unit], (legs, steps, pulls, units))."""
    scols = ['plan', 'leg', 'seq', 'kind', 'entry', 'x', 'y', 'z', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'comment']
    ucols = ['plan', 'leg', 'seq', 'idx', 'entry', 'x', 'y', 'z', 'role', 'comment']
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_plan (plan TEXT, map INTEGER, cc_priority TEXT, cc_always TEXT, kill_first TEXT,'
                         ' source TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_leg (plan TEXT, leg INTEGER, name TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_step (' + ', '.join(scols) + ');'
                         'CREATE TABLE ai_dungeon_step_unit (' + ', '.join(ucols) + ');')
        for path in files:
            sql = open(path, encoding='utf-8').read().replace('START TRANSACTION;', 'BEGIN;')
            sql = re.sub(r"(DELETE FROM|INSERT INTO) `ai_dungeon_boss`.*?;\n", '', sql, flags=re.S)
            db.executescript(sql)
        steps = {}
        for r in db.execute("SELECT %s FROM ai_dungeon_step WHERE plan = 'stratholme_undead'" % ','.join(scols)):
            st = dict(zip(scols, r))
            steps[(int(st['leg']), int(st['seq']))] = st
        units = [dict(zip(ucols, r)) for r in db.execute("SELECT %s FROM ai_dungeon_step_unit WHERE plan = 'stratholme_undead'"
                                                         % ','.join(ucols))]
        legs = db.execute("SELECT COUNT(*) FROM ai_dungeon_leg WHERE plan = 'stratholme_undead'").fetchone()[0]
    pulls = sum(1 for st in steps.values() if st['kind'] == 'pull')
    return steps, units, (legs, len(steps), pulls, len(units))


def _ud_tsv(path):
    for line in open(path, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        yield line.rstrip('\n').split('\t')


def _ud_seg_dist(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    n = dx * dx + dy * dy
    t = 0.0 if n == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / n))
    return math.hypot(p[0] - (a[0] + t * dx), p[1] - (a[1] + t * dy))


def _ud_lane_dist(p, lane):
    return min(_ud_seg_dist(p, lane[i], lane[(i + 1) % len(lane)]) for i in range(len(lane)))


def _ud_errors(steps, units, mesh=None, hops=None):
    """Every finding of the stand-pull rules on the replayed rows of stratholme_undead (legs 0 and 1 and the plan's unit rows)."""
    errors = []
    spawns, paths = P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < UD_POOL_GUID]
    by_guid = {s['guid']: s for s in spawns}
    form = {}
    for leader, member, _ai in _ud_tsv(UD_FORMATIONS):
        form[int(member)] = int(leader)
    order = sorted(steps)                                       # plan order: leg, seq
    pos = lambda r: (float(r['x']), float(r['y']), float(r['z']))
    # which spawn each unit row stands on (a pool alternate shares its twin's spot and is the twin's), and the pull rows that own it
    owner, row_guids = collections.defaultdict(list), collections.defaultdict(list)
    for u in sorted(units, key=lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))):
        best = None
        for s in spawns:
            if s['entry'] != int(u['entry']):
                continue
            d = math.hypot(s['x'] - float(u['x']), s['y'] - float(u['y']))
            if d <= 0.6 and (best is None or d < best[0]):
                best = (d, s['guid'])
        if best is None:
            continue
        key = (int(u['leg']), int(u['seq']))
        if best[1] not in row_guids[key]:
            row_guids[key].append(best[1])
            owner[best[1]].append(key)
    for g, keys in sorted(owner.items()):
        if len(keys) > 1:
            errors.append(f"the {by_guid[g]['entry']} spawn {g} is in {len(keys)} pull rows {keys} (a unit belongs to one pull)")

    def living(key):
        """The hostile units still alive when the row `key` starts: no earlier pull row owns them."""
        return [s for s in spawns if s['entry'] not in UD_NEUTRAL and
                not any(k < key for k in owner.get(s['guid'], ()))]

    citizens = [s for s in spawns if s['entry'] in UD_NEUTRAL]
    stands, chain, stands_pull = [], [], []
    for key in order:
        r = steps[key]
        if r['kind'] != 'pull' or not int(r['flags']) & 8192:
            continue
        leg, q = key
        st, rest = steps.get((leg, q - 1)), steps.get((leg, q - 2))
        if not st or st['kind'] != 'move' or st['comment'] != 'pull stand':
            errors.append(f"leg {leg} seq {q}: stand pull without a 'pull stand' move right before it")
            continue
        if not rest or rest['kind'] != 'rest' or int(rest['flags']) != 1048576 or math.dist(pos(rest), pos(st)) > 1.0:
            errors.append(f"leg {leg} seq {q}: stand pull without a rest on its stand right before the stand")
        at = pos(st)
        stands.append((leg, q - 1))
        stands_pull.append(key)
        guids = row_guids[key]
        if not guids:
            errors.append(f"leg {leg} seq {q}: the stand pull owns no unit row")
            continue
        label = f"leg {leg} seq {q} ({r['comment'][:36]})"
        living_now = living(key)
        # a formation is pulled whole: every member of a unit of the row is in the row
        for g in guids:
            for m in (k for k, v in form.items() if v == form.get(g)):
                if m in by_guid and m not in guids:
                    errors.append(f"{label}: formation member {m} ({by_guid[m]['entry']}) of {g} is in no unit row of it")
        patrols = [g for g in guids if by_guid[g]['path']]
        if patrols:
            if len(patrols) != len(guids):
                errors.append(f"{label}: a patroller's stand pull owns {len(guids) - len(patrols)} units that do not patrol (patrollers are pulled apart from packs)")
            lane = paths[by_guid[patrols[0]]['path']]
            node = min(lane, key=lambda n: math.hypot(at[0] - n[0], at[1] - n[1]))
            dn = _ud_lane_dist(at, lane)
            if not UD_LANE_WIN[0] <= dn <= UD_LANE_WIN[1] or abs(node[2] - at[2]) > 6.0:
                errors.append(f"{label}: the stand is {dn:.1f} yd from its lane (want {UD_LANE_WIN[0]:.0f}-{UD_LANE_WIN[1]:.0f}, same floor)")
            if math.hypot(float(r['x']) - node[0], float(r['y']) - node[1]) > 30.0 and _ud_lane_dist((float(r['x']), float(r['y'])), lane) > 1.5:
                errors.append(f"{label}: the row's centre is not on the loop")
            nxt = steps.get((leg, q + 1))
            if not nxt or nxt['kind'] != 'wait_clear' or int(nxt['timeout_s']) < 120 or float(nxt['radius']) <= 0:
                errors.append(f"{label}: the patroller's stand pull is not followed by a wait_clear of 120 s or more")
            # nothing else within the clearance of the stand
            for s in living_now:
                if s['guid'] in guids or s['path'] or abs(s['z'] - at[2]) >= 8.0:
                    continue
                if math.hypot(at[0] - s['x'], at[1] - s['y']) < UD_OTHER_CLEAR:
                    errors.append(f"{label}: the stand is {math.hypot(at[0] - s['x'], at[1] - s['y']):.1f} yd from the living {s['entry']} {s['guid']} (want {UD_OTHER_CLEAR:.0f} or more)")
        else:
            units_here = [by_guid[g] for g in guids]
            ds = [(math.hypot(at[0] - u['x'], at[1] - u['y']), u) for u in units_here if abs(u['z'] - at[2]) < 8.0]
            if not ds:
                errors.append(f"{label}: no unit of the row is on the stand's floor")
                continue
            dn, tgt = min(ds, key=lambda t: t[0])
            if not UD_SHOT[0] <= dn <= UD_SHOT[1]:
                errors.append(f"{label}: its stand is {dn:.1f} yd from the nearest unit (want {UD_SHOT[0]:.0f}-{UD_SHOT[1]:.0f})")
            for s in living_now:
                if s['guid'] in guids or s['path'] or abs(s['z'] - at[2]) >= 8.0:     # a patroller is not at its spawn: the lane rules read it
                    continue
                d = math.hypot(at[0] - s['x'], at[1] - s['y'])
                if d < UD_OTHER_CLEAR:
                    errors.append(f"{label}: the stand is {d:.1f} yd from the living {s['entry']} {s['guid']} (want {UD_OTHER_CLEAR:.0f} or more)")
                if abs(tgt['z'] - s['z']) < 8.0 and math.hypot(tgt['x'] - s['x'], tgt['y'] - s['y']) < UD_JOIN:
                    errors.append(f"{label}: the living {s['entry']} {s['guid']} stands under {UD_JOIN:.1f} yd from the unit the stand shoots first ({tgt['guid']}): it would join")
            cx = float(r['x']); cy = float(r['y'])
            for s in living_now:
                if s['guid'] not in guids and str(s['entry']) in r['entries'].split(',') and abs(s['z'] - float(r['z'])) < 8.0 \
                        and math.hypot(cx - s['x'], cy - s['y']) <= float(r['radius']):
                    errors.append(f"{label}: the row's circle holds the living {s['entry']} {s['guid']} of no unit row of it")
        for s in citizens:
            if abs(s['z'] - at[2]) <= 8.0 and math.hypot(at[0] - s['x'], at[1] - s['y']) < UD_CITIZEN:
                errors.append(f"{label}: the stand is under {UD_CITIZEN:.0f} yd from the citizen {s['guid']}")
        for s in living_now:
            if s['path'] and s['guid'] not in guids and abs(s['z'] - at[2]) <= 10.0 and not patrols:
                d = _ud_lane_dist(at, paths[s['path']])
                if d < UD_LANE_CLEAR and abs(paths[s['path']][0][2] - at[2]) < 10.0:
                    errors.append(f"{label}: the stand is {d:.1f} yd from the lane {s['path']} of the living {s['entry']} {s['guid']} (want {UD_LANE_CLEAR:.0f} or more)")
    # (2) every walk of legs 0 and 1 (from the party's last spot, plan_clearance's reading) is a complete navmesh walk
    if hops is not None:
        spot = None
        for key in order:
            r = steps[key]
            if r['kind'] == 'move':
                if key[0] in (0, 1) and spot is not None and math.dist(spot, pos(r)) > 0.5:
                    h = hops.get(key)
                    if not h or h[0] != 'complete' or h[2] > 1.0:
                        errors.append(f"leg {key[0]} seq {key[1]}: its walk is not a complete navmesh walk ({h[:3] if h else 'not probed'})")
                spot = pos(r)
            elif r['kind'] == 'boss' or (r['kind'] == 'pull' and not int(r['flags']) & 8192):
                if r['kind'] == 'pull' and key[0] in (0, 1) and spot is not None and math.dist(spot, pos(r)) > 0.5:
                    h = hops.get(key)      # the walk into a plain pull: complete, and its end within 5 yd of the row's centre (the run's off-mesh limit)
                    if not h or h[0] != 'complete' or h[2] > 5.0:
                        errors.append(f"leg {key[0]} seq {key[1]}: its walk into the pull is not a complete navmesh walk ({h[:3] if h else 'not probed'})")
                spot = pos(r)
    # (2b) every pull row of legs 0 and 1, stand or plain: its units stand in its circle (the row finds them by their spawn)
    for key in order:
        r = steps[key]
        if key[0] not in (0, 1) or r['kind'] != 'pull':
            continue
        for g in row_guids[key]:
            u = by_guid[g]
            if u['path']:       # a patroller is not at its spawn: the row's centre sits on its loop
                d, what = _ud_lane_dist((float(r['x']), float(r['y'])), paths[u['path']]), 'from its loop'
            else:
                d, what = math.hypot(float(r['x']) - u['x'], float(r['y']) - u['y']), "from the row's centre"
            if d > float(r['radius']) + 0.5:
                errors.append(f"leg {key[0]} seq {key[1]}: its unit {g} is {d:.1f} yd {what} (radius {float(r['radius']):.1f})")
    # (2c) the joiner rule: no hostile living unit that no pull row of the plan owns (it stays alive the whole run) within UD_JOINER of a pull row's
    # units (a patroller's row counts at its centre, on its loop: the unit is on its loop when the stand shoots it, not at its spawn)
    unowned = [s for s in spawns if s['entry'] not in UD_NEUTRAL and not owner.get(s['guid'])]
    for key in order:
        r = steps[key]
        if key[0] not in (0, 1) or r['kind'] != 'pull':
            continue
        for g in row_guids[key]:
            u = by_guid[g]
            at = (float(r['x']), float(r['y']), float(r['z'])) if u['path'] else (u['x'], u['y'], u['z'])
            for s in unowned:
                d = math.hypot(at[0] - s['x'], at[1] - s['y'])
                if d < UD_JOINER and abs(at[2] - s['z']) < 10.0:
                    errors.append(f"leg {key[0]} seq {key[1]}: its unit {g} ({u['entry']}) is {d:.1f} yd from the living {s['entry']} {s['guid']} that no pull row owns "
                                  f"(want {UD_JOINER:.1f} or more): it would join")
    # (2d) the shootable part of every patroller's lane: the stand pull goes out when the patroller comes into shot (UD_SHOT[1] + a tick's walk), at any point
    # of the part of its lane inside that, so no hostile unit that is still alive may stand within UD_JOINER of a lane point inside the shot of the stand
    # (it would join the patroller's fight). The hall's patrollers cross lone stationary units and packs that no stand can keep out of the shot (see
    # UD_SHOOT_PIN); every other patroller stand pull holds the rule.
    used_pins = set()
    for key in stands_pull:
        r, at = steps[key], pos(steps[(key[0], key[1] - 1)])
        for g in row_guids[key]:
            u = by_guid[g]
            if not u['path']:
                continue
            lane = paths[u['path']]
            pts = []
            for i in range(len(lane)):
                a, b = lane[i], lane[(i + 1) % len(lane)]
                n = max(1, int(math.dist(a, b) / 1.5))
                pts += [tuple(a[k] + (b[k] - a[k]) * t / n for k in range(3)) for t in range(n)]
            shoot = [p for p in pts if abs(p[2] - at[2]) < 10.0 and math.hypot(p[0] - at[0], p[1] - at[1]) <= UD_SHOT[1] - 0.5]
            for s in living(key):
                if s['guid'] in row_guids[key] or s['path']:
                    continue
                d = min((math.dist((s['x'], s['y'], s['z']), p) for p in shoot if abs(p[2] - s['z']) < 10.0), default=1e9)
                if d >= UD_JOINER:
                    continue
                pin = UD_SHOOT_PIN.get(g)
                if pin and d >= pin[0]:
                    used_pins.add(g)
                    continue
                errors.append(f"leg {key[0]} seq {key[1]}: the patroller {g} passes {d:.1f} yd from the living {s['entry']} {s['guid']} inside the shot of its stand "
                              f"(want {UD_JOINER:.1f} or more: the pack would join the patroller's fight)" + (f"; pinned floor {pin[0]}" if pin else ''))
    for g in UD_SHOOT_PIN:
        if g not in used_pins:
            errors.append(f"UD_SHOOT_PIN holds {g} but its stand pull no longer needs it (remove the pin)")
    # (3) every stand is a listed mesh point
    if mesh is not None:
        for key in stands:
            m = mesh.get(key)
            at = pos(steps[key])
            if not m or max(abs(m[1] - at[0]), abs(m[2] - at[1]), abs(m[3] - at[2])) > 0.002 or m[4] > UD_MESH_MOVE_MAX:
                errors.append(f"leg {key[0]} seq {key[1]}: the stand {at} is not on the navmesh list as a point within {UD_MESH_MOVE_MAX} yd")
    return errors


# plan_clearance.py (the shared check of TBF #1004): every walk 15 yd and every stand 25 yd off every living pack and patrol lane, in plan order,
# legs 0 and 1 (the street and the hall; the plan's later legs are the old plan's and are not held to it). One waiver (Barthilas's wake move below): the old plan's moves out of the
# arrival courtyard passed Magistrate Barthilas (boss 10435, 3663.2 -3619.1) at 3.7 yd, and he wakes for a player within 10 yd (the instance script
# makes him non-attackable, classic_boss_magistrate_barthilas clears it at 10 yd), so the walk goes north of him, 16 yd off, and only the move before
# his own boss row goes in (the waiver below, 8.6 yd).
UD_WAIVE = {
    # the one walk that must go within the 10 yd that wakes him: the move before the boss row ends 8.6 yd from Magistrate Barthilas (boss 10435, spawn
    # 20054237), who is NON_ATTACKABLE until a player is within 10 yd of him (his own script); the boss row waits for a pullable unit and would pause
    (0, 108, 'pack', 20054237): (8.0, 'the move before the boss row ends 8.6 yd from Magistrate Barthilas: his script clears NON_ATTACKABLE only within 10 yd'),
}


# plan_clearance on dev grew after this plan's live run (#1004 round 5+): the stand-fallback walk to a pull's own point, the
# lane/unit joiner rule, exact lane geometry and the walk/rest tiers now report risks the plan was never built against (the
# plan's own street/hall rules above still hold). The count is a ratchet: the plan may not add a finding.
UD_CLEARANCE_ERR_BASELINE = 175


def _ud_clearance(steps, units, hops):
    import plan_clearance as PC
    errors = PC.clearance_errors(steps, units, 329, hops={k: v[3] for k, v in hops.items()}, waive=UD_WAIVE, neutral=UD_NEUTRAL,
                                 scope=lambda q: q[0] in (0, 1))
    if len(errors) > UD_CLEARANCE_ERR_BASELINE:
        return ([f'plan_clearance finds {len(errors)} errors on legs 0 and 1, more than the {UD_CLEARANCE_ERR_BASELINE} the plan '
                 'was built against (the dev helper adds the stand-fallback walk and the lane/unit joiner rule)'] + errors[:10])
    return []


def test_stratholme_undead_live_fix():
    """TBF #1017: the first live run of stratholme_undead stopped at step 96. 2026_12_09_00 rewrites leg 0 (the street, old rows 11-20, 30, 31),
    leg 1 (the hall's entry and the pool room) and leg 3 (the pair of old row 18 goes to leg 1) and snaps the move points of the other legs. The
    rules: _ud_errors (every pack and patroller of the street and of the hall's entry is a stand pull from a mesh point that keeps the pack's
    distances, a rest before it, a wait after a patroller, complete walks 20 yd off every living unit, a unit in one pull row), the pool room's
    walk not through the liquid the run refused, every move point of the plan within 0.5 yd of the mesh, the old leg 3 pair not walked into,
    the header counts, and the migration idempotent and leg-scoped. Without the migration the rules run on the plan's own rows and fail."""
    problems = []
    base = os.path.join(ROOT, 'sql', 'world', UD_BASE)
    mig = os.path.join(ROOT, 'sql', 'world', UD_MIG)
    files = [base] + ([mig] if os.path.exists(mig) else [])
    steps, units, counts = _ud_replay(files)
    mesh = {(int(a[0]), int(a[1])): (a[2], float(a[3]), float(a[4]), float(a[5]), float(a[6]), float(a[7])) for a in _ud_tsv(UD_MESH)}
    hops = {(int(a[0]), int(a[1])): (a[2], float(a[3]), float(a[4]), [tuple(map(float, p.split(','))) for p in a[5].split()])
            for a in _ud_tsv(UD_HOPS)}
    problems += _ud_errors(steps, units, mesh, hops)
    problems += _ud_clearance(steps, units, hops)
    # the plan has stand pulls at all (the base has none): the street's pulls after leg 0 row 10 and the hall entry's
    leg0 = [steps[k] for k in sorted(steps) if k[0] == 0 and k[1] > 10 and steps[k]['kind'] == 'pull']
    plain = [r['comment'] for r in leg0 if not int(r['flags']) & 8192]
    if plain:
        problems.append(f'leg 0 pulls after row 10 that are not stand pulls: {plain[:4]}')
    if not os.path.exists(mig):
        return [f'{UD_MIG} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    # scope: legs 0, 1 and 3 are deleted and rewritten once per table, nothing else is deleted
    for t in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
        found = sorted(int(m.group(1)) for m in re.finditer(r"DELETE FROM `%s` WHERE `plan` = 'stratholme_undead' AND `leg` = (\d+);" % t, text))
        if found != [0, 1, 2, 3]:
            problems.append(f'{UD_MIG} deletes legs {found} of {t} (it rewrites legs 0, 1, 2 and 3 once each)')
    if re.search(r"DELETE FROM `ai_dungeon_(?:plan|leg|boss)`", text):
        problems.append(f'{UD_MIG} deletes plan, leg or boss rows (it is leg-scoped)')
    again, units2, _c2 = _ud_replay(files + [mig])
    key = lambda us: sorted((int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry'])) for u in us)
    if (again, key(units2)) != (steps, key(units)):
        problems.append(f'{UD_MIG} is not idempotent (running it twice changes the rows)')
    # legs 4 and 5 are the base's own bar the snapped moves (0.25-1.0 yd); legs 2 and 3 too bar the rows that moved to leg 1 (leg 2 rows 25 and 26: the
    # trio 20053805/6/7 and the Eye 20300838; leg 3 row 18: the pair, and the gargoyle 20053799 of row 8)
    base_steps, base_units, _bc = _ud_replay([base])
    gone = {2: {25, 26}, 3: {18}}
    def kept(leg):
        qs = sorted(q for (lg, q) in base_steps if lg == leg and q not in gone.get(leg, ()))
        return {(leg, i): base_steps[(leg, q)] for i, q in enumerate(qs)}, {q: i for i, q in enumerate(qs)}
    for leg in (2, 3, 4, 5):
        want, renum = kept(leg)
        got = {k: r for k, r in steps.items() if k[0] == leg}
        if sorted(got) != sorted(want):
            problems.append(f'leg {leg} has {len(got)} rows, the base plan less the moved ones has {len(want)}')
            continue
        for k, r in got.items():
            b = want[k]
            same = all(r[c] == b[c] for c in r if c not in ('x', 'y', 'z', 'seq'))
            if not same or (r['kind'] != 'move' and (r['x'], r['y'], r['z']) != (b['x'], b['y'], b['z'])) or \
                    math.dist((float(r['x']), float(r['y']), float(r['z'])), (float(b['x']), float(b['y']), float(b['z']))) > 1.1:
                problems.append(f'leg {leg} seq {k[1]} differs from the base plan beyond a snapped move point')
        want_units = sorted((leg, renum[int(u['seq'])], int(u['idx']), int(u['entry'])) for u in base_units
                            if int(u['leg']) == leg and int(u['seq']) in renum and not (leg == 3 and int(u['seq']) == 8 and u['role'] == 'patrol' and
                                                                                         abs(float(u['x']) - 3897.53) < 0.01))
        got_units = sorted((leg, int(u['seq']), int(u['idx']), int(u['entry'])) for u in units if int(u['leg']) == leg)
        if leg == 3:
            want_units = sorted((a, b, i, e) for (a, b, i, e) in want_units)     # idx may close the gap row 8 leaves
            strip = lambda us: sorted((a, b, e) for (a, b, i, e) in us)
            if strip(want_units) != strip(got_units):
                problems.append('leg 3 unit rows differ from the base plan less the pair and the gargoyle 20053799')
        elif want_units != got_units:
            problems.append(f'leg {leg} unit rows differ from the base plan')
    # the patrollers of the hall's lanes (the trio 20053805/6/7, the Eye 20300838, the gargoyles 20053799, 20053801, 20053803) are pulled in leg 1
    spawns, _paths = P.read_spawns(329)
    for names, gs in (('the trio', (20053805, 20053806, 20053807)), ('the Eye 20300838', (20300838,)), ('the gargoyle 20053799', (20053799,)),
                      ('the gargoyle 20053801', (20053801,)), ('the gargoyle 20053803', (20053803,)), ('the Eye 20300837', (20300837,))):
        legs_of = set()
        for g in gs:
            sp = next(x for x in spawns if x['guid'] == g)
            for u in units:
                if sp['entry'] == int(u['entry']) and math.hypot(sp['x'] - float(u['x']), sp['y'] - float(u['y'])) <= 0.6:
                    legs_of.add((int(u['leg']), steps[(int(u['leg']), int(u['seq']))]['flags'] & 8192))
        want = {(0, 8192)} if names == 'the Eye 20300837' else {(1, 8192)}
        if legs_of != want:
            problems.append(f'{names} is pulled in {sorted(legs_of)} (one stand pull of leg {sorted(want)[0][0]}: the hall and the street are clear of its lane)')
    # the pack of old leg 3 row 18 (the pair 10413/10464, 'the pack of step 159') is pulled in leg 1 before the entry's walk, and leg 3 has no row for it
    pair = {20053934, 20054413}
    pair_keys = set()
    for u in units:
        for s in spawns:
            if s['guid'] in pair and s['entry'] == int(u['entry']) and math.hypot(s['x'] - float(u['x']), s['y'] - float(u['y'])) <= 0.6:
                pair_keys.add((int(u['leg']), int(u['seq'])))
    if len(pair_keys) != 1 or next(iter(pair_keys))[0] != 1:
        problems.append(f"the pair 10413/10464 of old leg 3 row 18 is in pull rows {sorted(pair_keys)} (one row, in leg 1)")
    else:
        pk = next(iter(pair_keys))
        entry_moves = [k for k in steps if k[0] == 1 and steps[k]['kind'] == 'move' and 3780.0 <= float(steps[k]['x']) <= 3835.0 and float(steps[k]['y']) < -3598.0 and
                       steps[k]['comment'] == 'approach path']
        for k in entry_moves:
            if k < pk:
                problems.append(f"leg 1 seq {k[1]} ({steps[k]['x']} {steps[k]['y']}) walks into the hall's entry before the pair is pulled")
    # the pool room (old leg 1 rows 61-66): no walk after the door row passes the liquid the run refused at 3834.9 -3504.8
    door = max(k for k in steps if k[0] == 1 and steps[k]['kind'] == 'wait_object')
    for k in sorted(steps):
        if k[0] != 1 or k <= door or steps[k]['kind'] != 'move':
            continue
        h = hops.get(k)
        if not h:
            problems.append(f'leg 1 seq {k[1]} after the door row has no probed walk')
            continue
        d = min(_ud_seg_dist(UD_POOL_WET, h[3][i], h[3][i + 1]) for i in range(len(h[3]) - 1)) if len(h[3]) > 1 else \
            math.hypot(UD_POOL_WET[0] - h[3][0][0], UD_POOL_WET[1] - h[3][0][1])
        if d < 3.0 or h[0] != 'complete':
            problems.append(f'leg 1 seq {k[1]}: its walk from the south rim passes {d:.1f} yd from the liquid at {UD_POOL_WET} (the run refused it)')
    # Magistrate Barthilas (10435, 3663.2 -3619.1): his script clears NON_ATTACKABLE only for a player within 10 yd, so the boss row, which waits for a
    # pullable unit, needs the move before it to end inside that (and it is the one walk the waiver above lets near him)
    boss_keys = [k for k in steps if k[0] == 0 and steps[k]['kind'] == 'boss' and int(steps[k]['entry']) == 10435]
    if len(boss_keys) != 1:
        problems.append(f'leg 0 has {len(boss_keys)} boss rows of Magistrate Barthilas (10435), want 1')
    else:
        bk = boss_keys[0]
        before = steps.get((0, bk[1] - 1))
        bx, by = float(steps[bk]['x']), float(steps[bk]['y'])
        if not before or before['kind'] != 'move' or math.hypot(float(before['x']) - bx, float(before['y']) - by) > 9.5 or \
                abs(float(before['z']) - float(steps[bk]['z'])) > 6.0:
            problems.append("the move before Magistrate Barthilas's boss row does not end within 9.5 yd of him (he is non-attackable until a player is within 10 yd, so the boss "
                            "row would wait out its ceiling and pause)")
    # every move point of the plan is listed and within 0.5 yd of the mesh
    for key_, r in sorted(steps.items()):
        if r['kind'] != 'move':
            continue
        m = mesh.get(key_)
        if not m or max(abs(m[1] - float(r['x'])), abs(m[2] - float(r['y'])), abs(m[3] - float(r['z']))) > 0.002:
            problems.append(f'leg {key_[0]} seq {key_[1]}: the move point is not on the mesh list')
        elif m[4] > UD_MESH_MOVE_MAX:
            problems.append(f'leg {key_[0]} seq {key_[1]}: the move point is {m[4]:.2f} yd off the mesh (want {UD_MESH_MOVE_MAX} or less)')
    for key_ in mesh:
        if key_ not in steps or steps[key_]['kind'] != 'move':
            problems.append(f'the mesh list has a point for leg {key_[0]} seq {key_[1]}, which is not a move row')
    # the loader's own checks (tools/test_dungeon_plan_rows.cpp) on every row after the migration: none refused
    if shutil.which('g++') is not None:
        with tempfile.TemporaryDirectory() as work:
            tsv = os.path.join(work, 'rows.tsv')
            with open(tsv, 'w') as out:
                out.write('\t'.join(['P', 'stratholme_undead', '329']) + '\n')
                for key_, st in sorted(steps.items()):
                    out.write('\t'.join(['S', 'stratholme_undead', str(st['leg']), str(st['seq']), st['kind'], str(st['entry']),
                                         f"{float(st['x']):.3f}", f"{float(st['y']):.3f}", f"{float(st['z']):.3f}",
                                         f"{float(st['radius']):.3f}", str(st['item']), str(st['param']), str(st['flags']),
                                         str(st['timeout_s']), str(st['entries'])]) + '\n')
            binary = os.path.join(work, 'test_dungeon_plan_rows')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', os.path.join(REPO, 'tools', 'test_dungeon_plan_rows.cpp'),
                            '-o', binary], check=True)
            with open(tsv) as stdin:
                run = subprocess.run([binary], stdin=stdin, capture_output=True, text=True)
            lines = run.stdout.strip().splitlines()
            if run.returncode or not lines or not lines[-1].startswith('rows ') or not lines[-1].endswith(' refused 0'):
                problems.append(f"the loader refused rows of the plan after the migration: {run.stdout.strip()[:400]}")
    # the header counts
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_undead: map '):
            head = line
    mm = re.match(r'-- stratholme_undead: map 329, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != counts:
        problems.append(f'the header {head!r} does not say the replayed counts {counts}')
    return problems

# TBF #1209: stratholme_live leg 0 seq 159 pulled Malor the Zealous (11032) from a stand in his house, and the stand had no line of
# sight to him; the tank walked round to the post-boss hall, pulled him there, and the hall packs (old seq 163, 167, 171) killed four.
# Malor holds in his house and never joined, so the plan drops the pull and keeps the walk, rest and stand before it as the rest
# between Timmy and the hall.
SL_MALOR = '2026_12_10_13_tortoisebots_plan_stratholme_live_malor.sql'
# The hall's last pull was a patrol pull whose centre sat on the north node of the patroller's lane, so the party waited on its
# stand for the pack to come into sight; the 10420 pair of it never moves and never came (the run lost 10 min there).
SL_PAIR24 = '2026_12_10_42_tortoisebots_plan_stratholme_live_pair_24.sql'


def test_stratholme_live_malor():
    """TBF #1209: 2026_12_10_13 deletes leg 0 seq 159 (the stand pull of Malor the Zealous 11032, no line of sight from its stand)
    and its one unit row, and nothing else: every other row equals the plan without the file, no row of the plan lists 11032, the
    header counts are the final plan's, and a second run writes the same rows."""
    problems = []
    mig = os.path.join(ROOT, 'sql', 'world', SL_MALOR)
    if not os.path.exists(mig):
        return [f'{SL_MALOR} is missing']
    # the horror-first file (TBF #2209) moves seq 33-45, 67 and 199 too: this file's own rows are checked on the plan without it
    rows, units = final_plan('stratholme_live', skip=('horror_first', 'group37_rest_stand', 'timmy_summoned', 'mouth_stand'))
    old_rows, old_units = final_plan('stratholme_live', skip=('live_malor', 'horror_first', 'group37_rest_stand', 'timmy_summoned', 'mouth_stand'))
    malor = (0, 159)
    if malor not in old_rows or old_rows[malor]['kind'] != 'pull' or str(old_rows[malor]['entries']) != '11032':
        problems.append(f'the plan without the file has no leg 0 seq 159 pull of 11032: {old_rows.get(malor)}')
    if malor in rows:
        problems.append('leg 0 seq 159 is still in the plan')
    gone = [u for u in old_units if int(u['leg']) == 0 and int(u['seq']) == 159]
    if len(gone) != 1 or str(gone[0]['entry']) != '11032':
        problems.append(f'leg 0 seq 159 holds {[(u["idx"], u["entry"]) for u in gone]} unit rows, want exactly one of 11032')
    if any(int(u['leg']) == 0 and int(u['seq']) == 159 for u in units):
        problems.append('the unit row of leg 0 seq 159 is still in the plan')
    rest = {k: v for k, v in old_rows.items() if k != malor}
    if rest != rows:
        diff = sorted(set(rest) ^ set(rows) | {k for k in rest if k in rows and rest[k] != rows[k]})[:6]
        problems.append(f'the migration changes rows other than leg 0 seq 159: {diff}')
    if [u for u in old_units if not (int(u['leg']) == 0 and int(u['seq']) == 159)] != units:
        problems.append('the migration changes unit rows other than leg 0 seq 159')
    listed = [k for k, r in sorted(rows.items()) if '11032' in [e.strip() for e in str(r['entries']).split(',')]]
    if listed:
        problems.append(f'rows of the plan still list 11032: {listed[:4]}')
    if any(str(u['entry']) == '11032' for u in units):
        problems.append('a unit row still stands on 11032')
    text = open(mig, encoding='utf-8').read()
    if re.search(r"DELETE FROM `ai_dungeon_(?:plan|leg|boss)`", text):
        problems.append(f'{SL_MALOR} deletes plan, leg or boss rows (only leg 0 seq 159 goes)')
    found = sorted(m.group(1) for m in re.finditer(r"DELETE FROM `(\w+)` WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 159;", text))
    if found != ['ai_dungeon_step', 'ai_dungeon_step_unit']:
        problems.append(f'{SL_MALOR} must delete the leg 0 seq 159 unit row and step row once each: {found}')
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    counts = (329, len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    mm = re.match(r'-- stratholme_live: map (\d+), (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != counts:
        problems.append(f'the header {head!r} does not say the final plan counts {counts}')
    again_rows, again_units = apply_migration(rows, units, text, 'stratholme_live', source=SL_MALOR)
    if again_rows != rows or again_units != units:
        problems.append(f'{SL_MALOR} is not idempotent (running it twice changes the rows)')
    return problems


def test_stratholme_live_pair_24():
    """2026_12_10_42 moves leg 0 seq 172-174's stand to the 3646 -3114 spot the plan walked and pulled from at seq
    164-166, and makes seq 175 the stand pull of the static 10420 pair (20054089, 20054116) at its spawn, with the two patrollers
    of the old row riding along as patrol rows: the strat-full2-0941 run waited 600 s on the 3659 -3096 stand for the pair that
    never moves. The new stand keeps 22 yd from every spawn and patrol lane that is still alive at seq 174, inside 50 yd of the
    pair; the pull's centre sits on the pair and its radius covers the four rows; every other row is the plan without the file;
    the header counts are the final plan's; the file is idempotent."""
    problems = []
    mig = os.path.join(ROOT, 'sql', 'world', SL_PAIR24)
    # the horror-first file (TBF #2209) moves seq 33-45, 67 and 199 too: this file's own rows are checked on the plan without it
    rows, units = final_plan('stratholme_live', skip=('horror_first', 'group37_rest_stand', 'timmy_summoned', 'mouth_stand'))
    old_rows, old_units = final_plan('stratholme_live', skip=('live_pair_24', 'horror_first', 'group37_rest_stand', 'timmy_summoned', 'mouth_stand'))
    moved = ((0, 172), (0, 173), (0, 174))
    pull = (0, 175)
    stand = (3646.000, -3114.000, 134.940)
    centre = (3600.590, -3109.125, 134.163)
    pair = (20054089, 20054116)           # the static 10420 pair of the row
    four = (20054053, 20054081) + pair    # ... and its two patrollers
    note = ('pull group 24: the static 10420 pair (formation 20054089) at its spawn, stand pull from 3646 -3114; the two '
            'patrollers ride along as patrol rows (strat-full2-0941 steps 174-175)')
    # the plan without the file: the old stand of the walk and the patrol pull whose centre sat on the lane's north node
    for seq in (172, 173, 174):
        old = old_rows.get((0, seq))
        want_kind = 'rest' if seq == 173 else 'move'
        if not old or old['kind'] != want_kind:
            problems.append(f'the plan without the file has no leg 0 seq {seq} {want_kind} row')
        elif (round(float(old['x']), 3), round(float(old['y']), 3), round(float(old['z']), 3)) != (3659.0, -3096.0, 134.407):
            problems.append(f'the old leg 0 seq {seq} stand is at {old["x"]} {old["y"]} {old["z"]}, not 3659 -3096 134.407')
    old_pull = old_rows.get(pull)
    if (not old_pull or old_pull['kind'] != 'pull' or int(old_pull['flags']) != 8192 or int(old_pull['param']) != 12
            or abs(float(old_pull['radius']) - 8.0) > 0.001
            or (round(float(old_pull['x']), 2), round(float(old_pull['y']), 2)) != (3642.43, -3076.25)):
        problems.append(f'the plan without the file has no leg 0 seq 175 patrol-centre stand pull: {old_pull}')
    # A. the walk's three rows move to the seq 164-166 stand and change nothing else
    for seq in (172, 173, 174):
        r, old = rows.get((0, seq)), old_rows.get((0, seq))
        if not r:
            problems.append(f'leg 0 seq {seq} is gone')
            continue
        if (round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3)) != stand:
            problems.append(f'leg 0 seq {seq} stands at {r["x"]} {r["y"]} {r["z"]}, not {stand}')
        if seq == 173 and int(r['flags']) != 1048576:
            problems.append(f'leg 0 seq 173 is no full rest row (flags {r["flags"]})')
        if old is not None and {k: v for k, v in r.items() if k not in 'xyz'} != {k: v for k, v in old.items() if k not in 'xyz'}:
            problems.append(f'the file changes more than the point of leg 0 seq {seq}')
    # B. the pull is the pair's, at its spawn, with the patrollers as patrol rows
    if pull not in rows:
        problems.append('leg 0 seq 175 is gone')
    else:
        r = rows[pull]
        if r['kind'] != 'pull' or int(r['flags']) != 8192:
            problems.append(f'leg 0 seq 175 is no stand pull: kind {r["kind"]}, flags {r["flags"]}')
        if (round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3)) != centre:
            problems.append(f'leg 0 seq 175 has its centre at {r["x"]} {r["y"]} {r["z"]}, not {centre}')
        if abs(float(r['radius']) - 6.0) > 0.001:
            problems.append(f'leg 0 seq 175 has radius {r["radius"]}, not 6.0')
        if int(r['param']) != 0:
            problems.append(f'leg 0 seq 175 still names a patrol path (param {r["param"]})')
        if old_pull is not None and str(r['entries']) != str(old_pull['entries']):
            problems.append(f'leg 0 seq 175 pulls {r["entries"]}, not the old {old_pull["entries"]}')
        if r['comment'] != note:
            problems.append(f'leg 0 seq 175 comment is {r["comment"]!r}, not {note!r}')
        if len(note) > 255:
            problems.append(f'the comment is {len(note)} characters, the column holds 255')
    want_units = [(0, 10418, 'patrol'), (1, 10419, 'patrol'), (2, 10420, 'pack'), (3, 10420, 'pack')]
    newu = sorted((u for u in units if (int(u['leg']), int(u['seq'])) == pull), key=lambda u: int(u['idx']))
    oldu = sorted((u for u in old_units if (int(u['leg']), int(u['seq'])) == pull), key=lambda u: int(u['idx']))
    if [(int(u['idx']), int(u['entry']), u['role']) for u in newu] != want_units:
        problems.append(f'leg 0 seq 175 unit rows are {[(u["idx"], u["entry"], u["role"]) for u in newu]}, not {want_units}')
    elif [(u['x'], u['y'], u['z']) for u in newu] != [(u['x'], u['y'], u['z']) for u in oldu]:
        problems.append('the file moves the unit rows of leg 0 seq 175')
    # (1) the stand: 22 yd or more from every spawn and patrol lane still alive at seq 174, at most 50 yd from the pair
    at174 = rows.get((0, 174))
    at = (float(at174['x']), float(at174['y']), float(at174['z'])) if at174 else stand
    spawns, paths = P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < PC.POOL_GUID]
    by_guid = {s['guid']: s for s in spawns}
    owner, _per_row = PC.owners_of(units, spawns)
    owned = {g for g, q in owner.items() if q[0] == 0 and q[1] <= 175}
    for s in spawns:
        if s['guid'] in four or s['guid'] in owned:
            continue
        d = math.dist(at, (s['x'], s['y'], s['z']))
        if d < 22.0:
            problems.append(f'the leg 0 seq 174 stand is {d:.1f} yd from the living {s["entry"]} {s["guid"]} (want 22 or more)')
    for pid, nodes in sorted(paths.items()):
        pats = [s['guid'] for s in spawns if s['path'] == pid]
        if pats and all(g in owned for g in pats):
            continue
        for i in range(len(nodes)):
            d = seg_dist(at, nodes[i], nodes[(i + 1) % len(nodes)])
            if d < 22.0:
                problems.append(f'the leg 0 seq 174 stand is {d:.1f} yd from the living lane {pid} (want 22 or more)')
                break
    for g in pair:
        s = by_guid[g]
        d = math.hypot(at[0] - s['x'], at[1] - s['y'])
        if not 22.0 <= d <= 50.0:
            problems.append(f'the leg 0 seq 174 stand is {d:.1f} yd (in the plane) from the 10420 {g} (want 22 to 50)')
    # (2) the pull's centre is the pair's middle and its radius holds the four rows
    at175 = rows.get(pull)
    c = (float(at175['x']), float(at175['y']), float(at175['z'])) if at175 else centre
    if all(g in by_guid for g in pair):
        mid = tuple(sum(by_guid[g][c_] for g in pair) / 2.0 for c_ in 'xyz')
        if math.dist(c, mid) > 3.0:
            problems.append(f'leg 0 seq 175 centre {c} is {math.dist(c, mid):.2f} yd from the pair\'s middle {mid} '
                            '(want 3 or less)')
        radius = float(at175['radius']) if at175 else 0.0
        for u in newu:
            d = math.hypot(c[0] - float(u['x']), c[1] - float(u['y']))
            if d > radius:
                problems.append(f'leg 0 seq 175 radius {radius} does not hold its unit {u["idx"]} ({d:.2f} yd)')
    else:
        problems.append(f'spawns-map329.tsv has no 10420 spawn {[g for g in pair if g not in by_guid]}')
    # (3) every other row is the plan without the file
    touched = set(moved) | {pull}
    here = {k: v for k, v in rows.items() if k not in touched}
    before = {k: v for k, v in old_rows.items() if k not in touched}
    if here != before:
        diff = sorted(set(here) ^ set(before) | {k for k in here if k in before and here[k] != before[k]})[:6]
        problems.append(f'the file changes rows other than leg 0 seq 172-175: {diff}')
    shape = lambda us: [(int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), u['x'], u['y'], u['z'], u['role'])
                        for u in us]
    if shape(u for u in units if (int(u['leg']), int(u['seq'])) not in touched) != \
            shape(u for u in old_units if (int(u['leg']), int(u['seq'])) not in touched):
        problems.append('the file changes unit rows other than leg 0 seq 175')
    if not os.path.exists(mig):
        return [f'{SL_PAIR24} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    counts = (329, len({k[0] for k in rows}), len(rows), sum(1 for v in rows.values() if v['kind'] == 'pull'), len(units))
    mm = re.match(r'-- stratholme_live: map (\d+), (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != counts:
        problems.append(f'the header {head!r} does not say the final plan counts {counts}')
    if 'never edit this file once applied; add a newer migration' not in text:
        problems.append(f'{SL_PAIR24} does not say how it is edited once applied')
    again_rows, again_units = apply_migration(rows, units, text, 'stratholme_live', source=SL_PAIR24)
    if again_rows != rows or again_units != units:
        problems.append(f'{SL_PAIR24} is not idempotent (running it twice changes the rows)')
    # The box state: the plan the file was written against (every earlier migration, none of this one). Applying it there must
    # land on the same rows, and a second run must not move them again. The unit rows hold idx 0, so an unsigned `idx - 1`
    # guard aborts on the server; the overlay models that (apply_migration raises error 1690 on unsigned underflow).
    box_rows, box_units = apply_migration(old_rows, old_units, text, 'stratholme_live', source=SL_PAIR24)
    if box_rows != rows or box_units != units:
        diff = sorted(set(box_rows) ^ set(rows) | {k for k in box_rows if k in rows and box_rows[k] != rows[k]})[:6]
        problems.append(f'{SL_PAIR24} on the plan without it (the box state) writes other rows: {diff}')
    again_rows, again_units = apply_migration(box_rows, box_units, text, 'stratholme_live', source=SL_PAIR24)
    if again_rows != box_rows or again_units != box_units:
        problems.append(f'{SL_PAIR24} is not idempotent on the plan without it (the box state)')
    return problems


# TBF #2209: the strat-fall-2209 run (2026-12-10, level 60) wiped at step 36, the stand pull of group 5: the gate waited for the
# Patchwork Horror 10414 (patrol 20053943, path 800539430) to walk off, but its lap crosses the group 4 and group 5 fights and the
# tank read "nearest alive Patchwork Horror at 0.0 yd" mid-fight. The horror was only pulled at seq 44, after both groups. The same
# run paused at step 68 (the full rest's 60 s cap ran out at 58 % mana under the ordinary rest lines) and at step 198 (the group 27
# stand had no sight of the patroller 20054227's lap end; the plain pull after resume cleared with 0 deaths).
SL_HORROR = '2026_12_11_23_tortoisebots_plan_stratholme_live_horror_first.sql'
SL_HORROR_STAND = (3515.000, -3377.000, 134.604)
SL_G5_STAND = (3549.507, -3378.697, 132.762)


def test_stratholme_live_horror_first():
    """TBF #2209: 2026_12_11_23 puts the patrol horror before pull groups 4 and 5: seq 33-35 (the walk, full rest and stand) move
    to the horror's old stand 3515 -3377, seq 36 is its stand pull from the loop node 22.3 yd off, seq 37 is its wait_clear there;
    seq 41-43 (walk, rest, stand) and seq 45 move to the group-4 pull point 3549.507 -3378.697 (25.7 yd from group 5's nearest
    unit, 32 yd from the 10384 civilians), seq 44 pulls group 5 from 3540.460 -3348.300, a yard east of its own centre (all seven
    unit rows within 8.6 yd). Seq 67 becomes an ordinary rest before the full rest at seq 68 (its 60 s cap then starts fresh), and
    seq 199 becomes a plain pull (its stand had no sight of the 20054227 lap end). Every other row is the plan without the file,
    the counts stay 255/57/221, and the file is idempotent (also on the plan without it)."""
    problems = []
    rows, units = final_plan('stratholme_live', skip=('group37_rest_stand', 'timmy_summoned', 'mouth_stand'))
    old_rows, old_units = final_plan('stratholme_live', skip=('horror_first', 'group37_rest_stand', 'timmy_summoned', 'mouth_stand'))

    def shape(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), r['comment'])

    ordinary_rest = ('rest', 0, 3515.0, -3377.0, 134.604, 0.0, 0, 0, 1048576, 0, '',
                     'rest to the full lines before the pull (no fight forward past the stand)')
    group5_rest = ('rest', 0, 3549.507, -3378.697, 132.762, 0.0, 0, 0, 1048576, 0, '', 'rest to the full lines before the pull (no fight forward past the stand)')
    horror_note = ('patrol horror (20053943): stand pull first, before pull groups 4 and 5 whose fights its lap crosses '
                   '(strat-fall-2209 step 36); centre on its loop node 22.3 yd from the stand (path 800539430)')
    wait_note = ('wait for the patroller 20053943 (path 800539430): its stand pull goes out within a loop; '
                 'the wait holds up to 205 s')
    want = {
        (0, 33): ('move', 0, 3515.0, -3377.0, 134.604, 0.0, 0, 0, 0, 0, '', 'path to the pull stand'),
        (0, 34): ordinary_rest,
        (0, 35): ('move', 0, 3515.0, -3377.0, 134.604, 0.0, 0, 0, 0, 0, '', 'pull stand'),
        (0, 36): ('pull', 0, 3535.260, -3386.410, 132.376, 8.0, 0, 12, 8192, 0, '10414', horror_note),
        (0, 37): ('wait_clear', 0, 3515.0, -3377.0, 134.604, 8.0, 0, 0, 0, 205, '', wait_note),
        (0, 41): ('move', 0, 3549.507, -3378.697, 132.762, 0.0, 0, 0, 0, 0, '', 'path to the pull stand'),
        (0, 42): group5_rest,
        (0, 43): ('move', 0, 3549.507, -3378.697, 132.762, 0.0, 0, 0, 0, 0, '', 'pull stand'),
        (0, 44): ('pull', 0, 3540.460, -3348.300, 130.390, 9.5, 0, 0, 8192, 0, '10381,10382,10390,10391',
                  'pull group 5; stand pull (after the patrol horror, strat-fall-2209)'),
        (0, 45): ('move', 0, 3549.507, -3378.697, 132.762, 0.0, 0, 0, 0, 0, '', 'back on the group 5 stand'),
        (0, 67): ('rest', 0, 3629.958, -3330.831, 123.740, 0.0, 0, 0, 0, 0, '',
                  'rest to the ordinary lines first, where the last fight ended; the full rest after it then has its own 60 s '
                  '(strat-fall-2209 step 68: the cap ran out at 58 % mana)'),
        (0, 199): ('pull', 0, 3537.560, -3061.510, 135.668, 8.0, 0, 0, 0, 0, '10424,10426,10425',
                   'pull group 27: a plain pull (the 3561 -3061 stand has no sight of the 20054227 lap end, strat-fall-2209 step '
                   '198; the plain pull after resume cleared with 0 deaths)'),
    }
    for key, want_shape in sorted(want.items()):
        r = rows.get(key)
        if r is None:
            problems.append(f'leg {key[0]} seq {key[1]} is gone')
        elif shape(r) != want_shape:
            problems.append(f'leg {key[0]} seq {key[1]} is {shape(r)}, not {want_shape}')
        if len(want_shape[-1]) > 255:
            problems.append(f'the seq {key[1]} comment is {len(want_shape[-1])} characters, the column holds 255')
    # every other step and unit row is the plan without the file
    touched = set(want)
    here = {k: v for k, v in rows.items() if k not in touched}
    before = {k: v for k, v in old_rows.items() if k not in touched}
    if here != before:
        diff = sorted(set(here) ^ set(before) | {k for k in here if k in before and here[k] != before[k]})[:6]
        problems.append(f'the file changes rows other than leg 0 seq {sorted(k[1] for k in touched)}: {diff}')
    unit_shape = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                            round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])
    want_units = [(0, 36, 0, 10414, 3504.970, -3312.300, 130.530, 'pack', '')] + [
        (0, 44, i, e, x, y, z, 'pack', '') for i, e, x, y, z in (
            (0, 10381, 3539.780, -3343.310, 129.697), (1, 10382, 3534.210, -3345.590, 130.653),
            (2, 10390, 3544.590, -3340.910, 129.432), (3, 10390, 3535.890, -3351.380, 131.246),
            (4, 10390, 3540.670, -3351.090, 130.451), (5, 10391, 3537.680, -3355.870, 131.341),
            (6, 10391, 3543.400, -3349.950, 129.913))]
    got_units = sorted(unit_shape(u) for u in units if (int(u['leg']), int(u['seq'])) in ((0, 36), (0, 44)))
    if got_units != sorted(want_units):
        problems.append(f'leg 0 seq 36 and 44 unit rows are {got_units}, not {want_units}')
    untouched_units = {(0, 36), (0, 44)}
    if [(int(u['leg']), int(u['seq'])) for u in units if (int(u['leg']), int(u['seq'])) not in untouched_units] != \
            [(int(u['leg']), int(u['seq'])) for u in old_units if (int(u['leg']), int(u['seq'])) not in untouched_units]:
        problems.append('the file changes unit rows other than leg 0 seq 36 and 44')
    elif any(u != v for u, v in zip((u for u in units if (int(u['leg']), int(u['seq'])) not in untouched_units),
                                    (u for u in old_units if (int(u['leg']), int(u['seq'])) not in untouched_units))):
        problems.append('the file changes unit rows other than leg 0 seq 36 and 44')
    # the file adds or drops no step row, and leg 0 stays contiguous but for seq 159 (the malor file's deletion); the counts are
    # the final plan's
    leg0 = sorted(k[1] for k in rows if k[0] == 0)
    if sorted(rows) != sorted(old_rows):
        problems.append('the file adds or drops a step row')
    if leg0 != [s for s in range(leg0[-1] + 1) if s != 159]:
        problems.append(f'leg 0 seqs are not 0..{leg0[-1]} but the malor file\'s seq 159: {leg0[:8]}...')
    counts = (len({k[0] for k in rows}), len(rows), sum(1 for v in rows.values() if v['kind'] == 'pull'), len(units))
    if counts != (3, 255, 57, 221):
        problems.append(f'the plan counts are {counts}, not (3, 255, 57, 221)')
    # (2) the horror's pull: the only row on spawn 20053943 (entry 10414 is the east horror's too, seq 83), its stand 22-30 yd
    # off its centre, its wait_clear on that stand
    named = [k for k, r in sorted(rows.items()) if k[0] == 0 and '10414' in [e.strip() for e in str(r['entries']).split(',')]]
    if named != [(0, 36), (0, 83)]:
        problems.append(f'leg 0 rows naming 10414 are {named}, want seq 36 and the east horror at seq 83')
    spawns, _paths = P.read_spawns(329)
    horror = next((sp_ for sp_ in spawns if sp_['guid'] == 20053943), None)
    if horror is None:
        problems.append('spawns-map329.tsv has no 20053943 spawn')
    else:
        on = [k for k in named if any(int(u['leg']) == 0 and int(u['seq']) == k[1] and
                                      math.hypot(float(u['x']) - horror['x'], float(u['y']) - horror['y']) <= 0.6
                                      for u in units)]
        if on != [(0, 36)]:
            problems.append(f'leg 0 rows pulling the 20053943 spawn are {on}, want only seq 36')
    r36, stand = rows.get((0, 36)), rows.get((0, 35))
    if r36 and stand:
        d = math.dist(shape(stand)[2:5], shape(r36)[2:5])
        if not 22.0 <= d <= 30.0:
            problems.append(f'the seq 35 stand is {d:.1f} yd from the seq 36 centre (want 22 to 30)')
    wait = rows.get((0, 37))
    if not wait or wait['kind'] != 'wait_clear':
        problems.append('leg 0 seq 37 is no wait_clear')
    elif math.dist(shape(wait)[2:5], SL_HORROR_STAND) > 0.5:
        problems.append(f'leg 0 seq 37 waits at {shape(wait)[2:5]}, not on the seq 35 stand {SL_HORROR_STAND}')
    # group 5 pulls the horror's old rows; its stand is 22-30 yd from its nearest unit
    old36 = sorted(unit_shape(u) for u in old_units if int(u['leg']) == 0 and int(u['seq']) == 36)
    new44 = sorted(unit_shape(u) for u in units if int(u['leg']) == 0 and int(u['seq']) == 44)
    if [u[2:] for u in new44] != [u[2:] for u in old36] or len(new44) != 7:
        problems.append(f'leg 0 seq 44 unit rows are not the old seq 36 seven: {new44}')
    stand43 = rows.get((0, 43))
    if stand43 and new44:
        d = min(math.dist(shape(stand43)[2:5], u[4:7]) for u in new44)
        if not 22.0 <= d <= 30.0:
            problems.append(f'the seq 43 stand is {d:.1f} yd from the nearest group 5 unit (want 22 to 30)')
    # group 4 is untouched
    if rows.get((0, 40)) != old_rows.get((0, 40)):
        problems.append('the file changes the group 4 pull at leg 0 seq 40')
    # (3/4) the rests and the plain pull
    if not rows.get((0, 67)) or rows[(0, 67)]['kind'] != 'rest' or int(rows[(0, 67)]['flags']) != 0:
        problems.append(f'leg 0 seq 67 is no ordinary rest (flags {rows.get((0, 67), {}).get("flags")})')
    if not rows.get((0, 68)) or rows[(0, 68)]['kind'] != 'rest' or int(rows[(0, 68)]['flags']) != 1048576:
        problems.append(f'leg 0 seq 68 is no full rest (flags {rows.get((0, 68), {}).get("flags")})')
    if not rows.get((0, 199)) or int(rows[(0, 199)]['flags']) != 0:
        problems.append(f'leg 0 seq 199 is no plain pull (flags {rows.get((0, 199), {}).get("flags")})')
    # (5) the five moved points are on the navmesh list. The list is keyed by seq and the file swaps two points between the two
    # blocks, so each point is held by some row of the list, not necessarily at the seq it now sits on.
    points = [(m[1], m[2], m[3], m[4]) for m in _sl_mesh().values()]
    for key in ((0, 33), (0, 35), (0, 41), (0, 43), (0, 45)):
        r = rows.get(key)
        if not r:
            continue
        at = (float(r['x']), float(r['y']), float(r['z']))
        m = next((p for p in points if max(abs(p[0] - at[0]), abs(p[1] - at[1]), abs(p[2] - at[2])) <= 0.002), None)
        if m is None:
            problems.append(f'leg 0 seq {key[1]}: its point {at} is not on the navmesh list')
        elif m[3] > SL_MESH_MOVE_MAX:
            problems.append(f'leg 0 seq {key[1]}: its point is {m[3]:.2f} yd off the mesh (want {SL_MESH_MOVE_MAX} or less)')
    # (6/7) the header counts and idempotency, also when the file runs on the plan without it (the box state)
    mig = os.path.join(ROOT, 'sql', 'world', SL_HORROR)
    if not os.path.exists(mig):
        return [f'{SL_HORROR} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    mm = re.match(r'-- stratholme_live: map (\d+), (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != (329,) + counts:
        problems.append(f'the header {head!r} does not say the final plan counts {(329,) + counts}')
    if 'never edit this file once applied; add a newer migration' not in text:
        problems.append(f'{SL_HORROR} does not say how it is edited once applied')
    again_rows, again_units = apply_migration(rows, units, text, 'stratholme_live', source=SL_HORROR)
    if again_rows != rows or again_units != units:
        problems.append(f'{SL_HORROR} is not idempotent (running it twice changes the rows)')
    box_rows, box_units = apply_migration(old_rows, old_units, text, 'stratholme_live', source=SL_HORROR)
    if box_rows != rows or box_units != units:
        diff = sorted(set(box_rows) ^ set(rows) | {k for k in box_rows if k in rows and box_rows[k] != rows[k]})[:6]
        problems.append(f'{SL_HORROR} on the plan without it (the box state) writes other rows: {diff}')
    again_rows, again_units = apply_migration(box_rows, box_units, text, 'stratholme_live', source=SL_HORROR)
    if again_rows != box_rows or again_units != box_units:
        problems.append(f'{SL_HORROR} is not idempotent on the plan without it (the box state)')
    return problems


# TBF #2244: the strat-r6a-2244 run (2026-12-11, level 58) rested for pull group 37 at 3703 -3276, 26.4 yd from two of its seven
# units: the 10382 spawn 20052210 and the 10391 spawn 20053164, random wanderers (movetype 1) whose wander the spawn list gives no
# radius for. 25 s into the rest "Rarog running back with 7 attackers": the whole group came to the resting party, 3 deaths in 60 s
# (10382, 10381), 6 by 22:04 (10383 too, the cadavers' death spawn), 0 kills, and the run never left seq 109.
SL_GROUP37_REST_STAND_FIX = '2026_12_11_82_tortoisebots_plan_stratholme_live_group37_rest_stand.sql'
SL_GROUP37_STAND = (3699.760, -3277.920, 129.317)
SL_GROUP32_STAND = (3676.000, -3292.000, 128.227)
SL_GROUP37_GUID = (20052210, 20053164)   # the two wandering cadavers the old rest drew
SL_REST_CLEAR = 35.0                     # the rest's floor off every living hostile unit (the 26.4 yd the old rest stood at drew them)
SL_WALK_CLEAR = 29.5                     # the walk into the group 37 stand (in shot, one yard under the 30.5 yd the plan stands at)
SL_PULL_WALK_CLEAR = 25.0                # the walk out of it, at the same floor as plan_clearance's stands


def test_stratholme_live_group37_rest_stand():
    """TBF #2244: 2026_12_11_82 moves the walk, full rest and stand before pull group 37 (leg 0 seq 107-109) from 3703 -3276, where
    the rest drew all seven units of the group, back to the group 32 stand 3676 -3292 128.227 (57.6 yd from the group) and to the
    pull's stand 3699.760 -3277.920 129.317 (30.1 yd from the two wanders, 71.2 yd from the next living unit). The rest is 35 yd or
    more from every living hostile unit, the stand 29.5-31 yd from the group's nearest unit and 32 yd or more from every other
    living unit and lane, and the walks into and out of the stand are clear. Every other row and every unit row is the plan without
    the file, the counts stay 255/57/221, plan_clearance finds no new error on seq 103-112, and the file is idempotent (also on the
    plan without it)."""
    problems = []
    rows, units = final_plan('stratholme_live', skip=('timmy_summoned', 'mouth_stand'))
    old_rows, old_units = final_plan('stratholme_live', skip=('group37_rest_stand', 'timmy_summoned', 'mouth_stand'))

    def shape(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), r['comment'])

    want = {
        (0, 107): ('move', 0, 3676.0, -3292.0, 128.227, 0.0, 0, 0, 0, 0, '',
                   'back on the group 32 stand: 57.6 yd from group 37 (at 3703 -3276, 26.4 yd from its wandering cadavers, the rest '
                   'drew all seven, strat-r6a-2244)'),
        (0, 108): ('rest', 0, 3676.0, -3292.0, 128.227, 0.0, 0, 0, 1048576, 0, '',
                   'rest to the full lines before pull group 37, 57.6 yd from it (no fight forward past the stand)'),
        (0, 109): ('move', 0, 3699.76, -3277.92, 129.317, 0.0, 0, 0, 0, 0, '',
                   'pull group 37 stand: 30.1 yd from its nearest cadavers 20052210/20053164 (wanderers), every other living unit '
                   '71 yd or more; on the road from the group 32 stand (strat-r6a-2244)'),
    }
    for key, want_shape in sorted(want.items()):
        r = rows.get(key)
        if r is None:
            problems.append(f'leg {key[0]} seq {key[1]} is gone')
        elif shape(r) != want_shape:
            problems.append(f'leg {key[0]} seq {key[1]} is {shape(r)}, not {want_shape}')
        if len(want_shape[-1]) > 255:
            problems.append(f'the seq {key[1]} comment is {len(want_shape[-1])} characters, the column holds 255')
    # every other step and every unit row is the plan without the file
    touched = set(want)
    here = {k: v for k, v in rows.items() if k not in touched}
    before = {k: v for k, v in old_rows.items() if k not in touched}
    if here != before:
        diff = sorted(set(here) ^ set(before) | {k for k in here if k in before and here[k] != before[k]})[:6]
        problems.append(f'the file changes rows other than leg 0 seq {sorted(k[1] for k in touched)}: {diff}')
    unit_shape = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                            round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])
    if [unit_shape(u) for u in units] != [unit_shape(u) for u in old_units]:
        problems.append('the file changes a unit row')
    counts = (len({k[0] for k in rows}), len(rows), sum(1 for v in rows.values() if v['kind'] == 'pull'), len(units))
    if counts != (3, 255, 57, 221):
        problems.append(f'the plan counts are {counts}, not (3, 255, 57, 221)')
    # the liveness of every row the file moves, with plan_clearance's own spawn reading: pool alternates out, the citizens left out of
    # the owners, a mover matched within 15 yd of its spawn or lane
    spawns, paths = P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < SL_POOL_GUID]
    hostile = [s for s in spawns if s['entry'] not in SL_NEUTRAL]
    neutral = [s for s in spawns if s['entry'] in SL_NEUTRAL]
    by_guid = {s['guid']: s for s in spawns}
    owner, per_row = PC.owners_of(units, hostile, paths, 15.0)

    def living(q):
        return [s for s in hostile if owner.get(s['guid']) is None or owner[s['guid']] > q]

    def live_lanes(q):
        return [pid for pid in sorted(paths)
                if any(s['path'] == pid and (owner.get(s['guid']) is None or owner[s['guid']] > q) for s in hostile)]

    def together(p, s):
        return abs(s['z'] - p[2]) <= 8.0

    def flat(p, s):
        return math.hypot(p[0] - s['x'], p[1] - s['y'])

    def lane_yd(pid, p):
        return min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[pid], closed=True))

    # a. the rest: 35 yd off every living hostile unit, 25 yd off every living lane, 12 yd off every citizen
    rest = shape(rows[(0, 108)])[2:5]
    for s in living((0, 108)):
        if together(rest, s) and flat(rest, s) < SL_REST_CLEAR:
            problems.append(f'the seq 108 rest is {flat(rest, s):.1f} yd from the living {s["entry"]} {s["guid"]} '
                            f'(want {SL_REST_CLEAR:.0f} or more)')
    for pid in live_lanes((0, 108)):
        if lane_yd(pid, rest) < SL_OTHER_CLEAR:
            problems.append(f'the seq 108 rest is {lane_yd(pid, rest):.1f} yd from the living lane {pid} (want {SL_OTHER_CLEAR:.0f} or more)')
    for s in neutral:
        if together(rest, s) and flat(rest, s) < 12.0:
            problems.append(f'the seq 108 rest is {flat(rest, s):.1f} yd from the citizen {s["guid"]} (want 12 or more)')
    # b. the stand: 29.5-31 yd from group 37's nearest unit, 32 yd off every other living unit, 25 yd off every living lane
    stand = shape(rows[(0, 109)])[2:5]
    own = per_row.get((0, 110), [])
    if len(own) != 7:
        problems.append(f'leg 0 seq 110 owns {len(own)} units, not the group\'s seven')
    near_own = min((flat(stand, by_guid[g]) for g in own if g in by_guid), default=None)
    if near_own is None or not 29.5 <= near_own <= 31.0:
        problems.append(f'the seq 109 stand is {near_own} yd from group 37\'s nearest unit (want 29.5 to 31)')
    for s in living((0, 109)):
        if s['guid'] in own or not together(stand, s):
            continue
        if flat(stand, s) < 32.0:
            problems.append(f'the seq 109 stand is {flat(stand, s):.1f} yd from the living {s["entry"]} {s["guid"]} '
                            '(want 32 or more)')
    for pid in live_lanes((0, 109)):
        if lane_yd(pid, stand) < SL_OTHER_CLEAR:
            problems.append(f'the seq 109 stand is {lane_yd(pid, stand):.1f} yd from the living lane {pid} (want {SL_OTHER_CLEAR:.0f} or more)')
    for s in neutral:
        if together(stand, s) and flat(stand, s) < 12.0:
            problems.append(f'the seq 109 stand is {flat(stand, s):.1f} yd from the citizen {s["guid"]} (want 12 or more)')
    # c. the walks: into the stand from the group 32 stand (with group 32 dead, the group 37 pull ahead) and out of it (group 37 dead)
    at = lambda q: shape(rows[q])[2:5]
    walk = [(at((0, 105)), at((0, 107))), (at((0, 107)), at((0, 109)))]
    for s in living((0, 106)):
        if not together(at((0, 109)), s):
            continue
        d = min(_sl_seg_dist((s['x'], s['y']), (a[0], a[1]), (b[0], b[1])) for a, b in walk)
        if d < SL_WALK_CLEAR:
            problems.append(f'the walk into the seq 109 stand passes {d:.1f} yd from the living {s["entry"]} {s["guid"]} '
                            f'(want {SL_WALK_CLEAR} or more)')
    out = (at((0, 109)), at((0, 111)))
    for s in living((0, 111)):
        if not together(out[1], s):
            continue
        d = _sl_seg_dist((s['x'], s['y']), (out[0][0], out[0][1]), (out[1][0], out[1][1]))
        if d < SL_PULL_WALK_CLEAR:
            problems.append(f'the walk out of the seq 109 stand passes {d:.1f} yd from the living {s["entry"]} {s["guid"]} '
                            f'(want {SL_PULL_WALK_CLEAR:.0f} or more)')
    # plan_clearance over the rows the file can touch, as the plan's other checks run it: no error on seq 107-109 and the same
    # errors on the other rows as the plan without the file
    waive = {(0, seq, 'lane', pid): (floor, SL_LANE_WHY[(seq, pid)]) for (seq, pid), floor in SL_LANE_FLOOR.items()}
    hops = {k: v[3] for k, v in _sl_hops().items()}
    span = lambda q: q[0] == 0 and 103 <= q[1] <= 112
    after = PC.clearance_errors(rows, units, 329, hops=hops, waive=waive, neutral=SL_NEUTRAL, scope=span)
    was = PC.clearance_errors(old_rows, old_units, 329, hops=hops, waive=waive, neutral=SL_NEUTRAL, scope=span)
    print(f'stratholme_live group37 rest/stand clearance (leg 0 seq 103-112): {len(was)} errors before, {len(after)} after')
    moved = {107, 108, 109}
    named = lambda errs: [e for e in errs if int(re.match(r'leg \d+ seq (\d+)', e).group(1)) in moved]
    rest_of = lambda errs: [e for e in errs if int(re.match(r'leg \d+ seq (\d+)', e).group(1)) not in moved]
    for e in named(after):
        problems.append(f'plan_clearance on a moved row: {e}')
    if rest_of(after) != rest_of(was):
        problems.append(f'plan_clearance errors on seq 103-106 and 110-112 change: {rest_of(was)} -> {rest_of(after)}')
    # the header counts and idempotency, also on the plan without the file
    mig = os.path.join(ROOT, 'sql', 'world', SL_GROUP37_REST_STAND_FIX)
    if not os.path.exists(mig):
        return [f'{SL_GROUP37_REST_STAND_FIX} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    mm = re.match(r'-- stratholme_live: map (\d+), (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != (329,) + counts:
        problems.append(f'the header {head!r} does not say the final plan counts {(329,) + counts}')
    if 'never edit this file once applied; add a newer migration' not in text:
        problems.append(f'{SL_GROUP37_REST_STAND_FIX} does not say how it is edited once applied')
    again_rows, again_units = apply_migration(rows, units, text, 'stratholme_live', source=SL_GROUP37_REST_STAND_FIX)
    if again_rows != rows or again_units != units:
        problems.append(f'{SL_GROUP37_REST_STAND_FIX} is not idempotent (running it twice changes the rows)')
    box_rows, box_units = apply_migration(old_rows, old_units, text, 'stratholme_live', source=SL_GROUP37_REST_STAND_FIX)
    if box_rows != rows or box_units != units:
        diff = sorted(set(box_rows) ^ set(rows) | {k for k in box_rows if k in rows and box_rows[k] != rows[k]})[:6]
        problems.append(f'{SL_GROUP37_REST_STAND_FIX} on the plan without it (the box state) writes other rows: {diff}')
    again_rows, again_units = apply_migration(box_rows, box_units, text, 'stratholme_live', source=SL_GROUP37_REST_STAND_FIX)
    if again_rows != box_rows or again_units != box_units:
        problems.append(f'{SL_GROUP37_REST_STAND_FIX} is not idempotent on the plan without it (the box state)')
    return problems


# TBF #2244 (run strat-r7b-0717): Timmy the Cruel (10808) has no spawn row on map 329. The Crimson Guardsman spawn 20054070
# (10418, 3664.29 -3157.06 128.357), unit index 1 of the pull at leg 0 seq 142, summons him at 3614.7 -3187.64 131.406 on its
# death and unsummons itself; Timmy leaves no corpse on his own death. The party killed him at step 146/147, so at his boss row
# (seq 155) he was neither alive nor dead within 30 yd and the row's kPlanFlagNoSkip paused the run twice. 2026_12_12_90 drops
# NoSkip and the 180 s wait: an absent Timmy is waived after 30 s, one alive at his spot is pulled as before.
STRAT_LIVE_TIMMY_SUMMONED_FIX = '2026_12_12_90_tortoisebots_plan_stratholme_live_timmy_summoned.sql'
SL_TIMMY_SPAWNER = 20054070
SL_TIMMY_COMMENT = ('Timmy the Cruel: summoned by the death of Crimson Guardsman 20054070 (row 142) and gone without a corpse '
                    'when he dies; waived when absent after 30 s, pulled when alive at his spot (strat-r7b-0717)')
SL_ROUTE_GATES = ('open', 'wait_object', 'use_on')   # ai::PlanStepIsRouteGate


def test_stratholme_live_timmy_summoned():
    """TBF #2244: Timmy the Cruel's boss row (leg 0 seq 155) may be waived, because ForeverCore summons him from the Crimson
    Guardsman 20054070 (unit index 1 of the pull at seq 142) and he leaves no corpse. The row stays at 3614.7 -3187.64 131.406,
    drops kPlanFlagNoSkip, waits 30 s and carries the comment on where he comes from; no unit row is added and every other step
    and unit row is the plan without the file. No route gate follows before leg 0's next pull or boss, so the loader cannot set
    NoSkip back; the spawner is owned by seq 142; plan_clearance finds the same errors as before, whole plan and leg 0 seq
    109-175 (this file moves no row); and the file is idempotent, also on the plan without it."""
    problems = []
    rows, units = final_plan('stratholme_live', skip='mouth_stand')
    old_rows, old_units = final_plan('stratholme_live', skip=('timmy_summoned', 'mouth_stand'))
    counts = (len({k[0] for k in rows}), len(rows), sum(1 for v in rows.values() if v['kind'] == 'pull'), len(units))

    def shape(s):
        return (s['kind'], int(s['entry']), round(float(s['x']), 3), round(float(s['y']), 3), round(float(s['z']), 3),
                round(float(s['radius']), 3), int(s['item']), int(s['param']), int(s['flags']), int(s['timeout_s']),
                str(s['entries']), s['comment'])

    # 1. the row itself, and nothing else moved
    r = rows.get((0, 155))
    want_shape = ('boss', 10808, 3614.7, -3187.64, 131.406, 0.0, 0, 0, 0, 30, '', SL_TIMMY_COMMENT)
    if r is None:
        problems.append('leg 0 seq 155 (Timmy the Cruel) is gone')
    elif shape(r) != want_shape:
        problems.append(f'leg 0 seq 155 is {shape(r)}, not {want_shape}')
    if len(SL_TIMMY_COMMENT) > 255:
        problems.append(f'the seq 155 comment is {len(SL_TIMMY_COMMENT)} characters, the column holds 255')
    if [u for u in units if (int(u['leg']), int(u['seq'])) == (0, 155)]:
        problems.append('leg 0 seq 155 has a unit row (Timmy has no spawn row on map 329)')
    here = {k: shape(v) for k, v in rows.items() if k != (0, 155)}
    before = {k: shape(v) for k, v in old_rows.items() if k != (0, 155)}
    if here != before:
        diff = sorted(set(here) ^ set(before) | {k for k in here if k in before and here[k] != before[k]})[:6]
        problems.append(f'the file changes rows other than leg 0 seq 155: {diff}')
    unit_shape = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                            round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])
    if [unit_shape(u) for u in units] != [unit_shape(u) for u in old_units]:
        problems.append('the file changes a unit row')
    if counts != (3, 255, 57, 221):
        problems.append(f'the plan counts are {counts}, not (3, 255, 57, 221)')
    # 2. no route gate between seq 155 and leg 0's next pull or boss: the loader would set NoSkip again
    later = sorted(k for k in rows if k[0] == 0 and k[1] > 155)
    nxt = next((k for k in later if rows[k]['kind'] in ('pull', 'boss')), None)
    if nxt is None:
        problems.append('leg 0 has no pull or boss after seq 155')
    else:
        gates = [k for k in later if k < nxt and rows[k]['kind'] in SL_ROUTE_GATES]
        if gates:
            problems.append(f'a route gate {gates} stands between seq 155 and the next pull or boss {nxt}: the loader sets NoSkip back')
    # 3. Timmy's spawner is the unit index 1 of the pull at seq 142
    spawns, paths = P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < SL_POOL_GUID]
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)
    if owner.get(SL_TIMMY_SPAWNER) != (0, 142):
        problems.append(f'the spawn {SL_TIMMY_SPAWNER} is owned by {owner.get(SL_TIMMY_SPAWNER)}, not the pull at leg 0 seq 142')
    elif SL_TIMMY_SPAWNER not in per_row.get((0, 142), []):
        problems.append(f'the pull at leg 0 seq 142 does not own the spawn {SL_TIMMY_SPAWNER}')
    # 4. plan_clearance: the same errors as before, whole plan and leg 0 seq 109-175 (the file moves no row)
    for label, scope in (('whole plan', None), ('leg 0 seq 109-175', PC.scope_rows((0, 109, 175)))):
        kw = {} if scope is None else {'scope': scope}
        was = PC.clearance_errors(old_rows, old_units, 329, **kw)
        after = PC.clearance_errors(rows, units, 329, **kw)
        print(f'stratholme_live timmy clearance ({label}): {len(was)} errors before, {len(after)} after')
        if after != was:
            problems.append(f'plan_clearance errors change on the {label}: {len(was)} -> {len(after)}')
    # the stands and walks around Timmy's summon point, as the lead reads them: nearest living unit and lane of every row
    hostile = [s for s in spawns if s['entry'] not in SL_NEUTRAL]

    def living(q):
        return [s for s in hostile if owner.get(s['guid']) is None or owner[s['guid']] > q]

    def live_lanes(q):
        return [pid for pid in sorted(paths)
                if any(s['path'] == pid and (owner.get(s['guid']) is None or owner[s['guid']] > q) for s in hostile)]

    def lane_yd(pid, p):
        return min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[pid], closed=True))

    for q in range(142, 156):
        r = rows.get((0, q))
        if r is None:
            continue
        p = (float(r['x']), float(r['y']), float(r['z']))
        near = sorted((math.hypot(p[0] - s['x'], p[1] - s['y']), s['guid'], s['entry'])
                      for s in living((0, q)) if abs(s['z'] - p[2]) <= 8.0)
        lanes = sorted((lane_yd(pid, p), pid) for pid in live_lanes((0, q)))
        unit = f'{near[0][2]} {near[0][1]} at {near[0][0]:.1f} yd' if near else 'none'
        lane = f'{lanes[0][1]} at {lanes[0][0]:.1f} yd' if lanes and lanes[0][0] < 1e8 else 'none'
        print(f'stratholme_live timmy row (0,{q}) {r["kind"]}: nearest living unit {unit}, nearest living lane {lane}')
    # 5. the header counts, the one UPDATE and idempotency, also on the plan without the file
    mig = os.path.join(ROOT, 'sql', 'world', STRAT_LIVE_TIMMY_SUMMONED_FIX)
    if not os.path.exists(mig):
        return [f'{STRAT_LIVE_TIMMY_SUMMONED_FIX} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    mm = re.match(r'-- stratholme_live: map (\d+), (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != (329,) + counts:
        problems.append(f'the header {head!r} does not say the final plan counts {(329,) + counts}')
    if 'never edit this file once applied; add a newer migration' not in text:
        problems.append(f'{STRAT_LIVE_TIMMY_SUMMONED_FIX} does not say how it is edited once applied')
    updates = re.findall(r"\bUPDATE\s+`?ai_dungeon_step`?\s+SET\s+(.*?)\bWHERE\s+(.*?);", text, re.S)
    if len(updates) != 1 or 'ABS' in updates[0][1]:
        problems.append(f'{STRAT_LIVE_TIMMY_SUMMONED_FIX} must be one UPDATE keyed by plan, leg and seq (not a float guard): {updates}')
    again_rows, again_units = apply_migration(rows, units, text, 'stratholme_live', source=STRAT_LIVE_TIMMY_SUMMONED_FIX)
    if again_rows != rows or again_units != units:
        problems.append(f'{STRAT_LIVE_TIMMY_SUMMONED_FIX} is not idempotent (running it twice changes the rows)')
    box_rows, box_units = apply_migration(old_rows, old_units, text, 'stratholme_live', source=STRAT_LIVE_TIMMY_SUMMONED_FIX)
    if box_rows != rows or box_units != units:
        diff = sorted(set(box_rows) ^ set(rows) | {k for k in box_rows if k in rows and box_rows[k] != rows[k]})[:6]
        problems.append(f'{STRAT_LIVE_TIMMY_SUMMONED_FIX} on the plan without it (the box state) writes other rows: {diff}')
    again_rows, again_units = apply_migration(box_rows, box_units, text, 'stratholme_live', source=STRAT_LIVE_TIMMY_SUMMONED_FIX)
    if again_rows != box_rows or again_units != box_units:
        problems.append(f'{STRAT_LIVE_TIMMY_SUMMONED_FIX} is not idempotent on the plan without it (the box state)')
    return problems


# TBF #2244 (run strat-r8b-1054): the middle pair of pairs' stand (leg 0 seq 167) at 3646 -3114 134.94 had no line of sight to the
# pair's 10418 units ("stand-pull-no-los ... 23.6 yd"), and the stand pull opened 24.5 yd further in, at 3645.9 -3089.5 134.1.
# That open point is 12.8 yd from the lane the group-24 patrol pair walks, so the pair came with the pack (3x 10418, 3x 10419, 5
# Summoned Water Elementals 10955), 12 deaths and a wipe. 2026_12_12_95 moves the hall's walk, full rest and stand (seq 164-166)
# to the corner of walk hop (0,168) just inside the east mouth, 3652 -3106.4 134.14: 29.4 yd from the pair's nearest unit
# 20054068, 30.2 and 25.0 yd from the two group-24 patrol lanes.
STRAT_LIVE_MOUTH_STAND_FIX = '2026_12_12_95_tortoisebots_plan_stratholme_live_mouth_stand.sql'
SL_MOUTH_STAND = (3652.000, -3106.400, 134.140)
SL_MOUTH_ROWS = (164, 165, 166)
SL_MOUTH_HOP = (0, 168)
SL_MOUTH_TARGET = 20054068        # the middle pair's 10418 spawn nearest the new stand
SL_MOUTH_MOUTH = (0, 163)         # the east mouth pull, dead by the time the stand is used
SL_MOUTH_PULL = (0, 167)
SL_MOUTH_LANES = (800540530, 800540810)   # the group-24 patrol pair's two lanes
SL_MOUTH_LANE_CLEAR = 22.0        # a stand inside a lane's aggro is a deadlock: the patrol joins the pull


def test_stratholme_live_mouth_stand():
    """TBF #2244: the stand of the hall's middle pair of pairs (leg 0 seq 167) had no line of sight to the pull and its stand pull
    opened beside the group-24 patrol pair's lane, which came with the pack and wiped the run. 2026_12_12_95 moves the walk, full
    rest and stand (leg 0 seq 164-166) to the corner of walk hop (0,168) just inside the hall's east mouth, 3652 -3106.4 134.14:
    29.4 yd from the pair's nearest unit 20054068 (inside the tank's 22-30 yd shot), 30.2 and 25.0 yd from the two patrol lanes,
    and 25 yd or more from every other living unit (30.2 from the north trio's 20054088, 37.1 from Malor 20052122, 50 or more
    from the static 10420 pair of group 24). The rows keep their kind, comment, flags and radius, and every other step and unit
    row is the plan without the file (counts stay 255/57/221); plan_clearance finds no new error on seq 164-167 (whole plan and
    leg 0 seq 160-176); and the file is three UPDATEs by plan, leg and seq, idempotent, also on the plan without it."""
    problems = []
    rows, units = final_plan('stratholme_live')
    old_rows, old_units = final_plan('stratholme_live', skip='mouth_stand')
    counts = (len({k[0] for k in rows}), len(rows), sum(1 for v in rows.values() if v['kind'] == 'pull'), len(units))
    if counts != (3, 255, 57, 221):
        problems.append(f'the plan counts are {counts}, not (3, 255, 57, 221)')

    def xyz(r):
        return (round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3))

    def shape(r):
        return (r['kind'], int(r['entry']), xyz(r), round(float(r['radius']), 3), int(r['item']), int(r['param']),
                int(r['flags']), int(r['timeout_s']), str(r['entries']), r['comment'])

    # 1. the three rows sit on the new point and keep everything else; no other step and no unit row moved
    moved = {(0, q) for q in SL_MOUTH_ROWS}
    want = (round(SL_MOUTH_STAND[0], 3), round(SL_MOUTH_STAND[1], 3), round(SL_MOUTH_STAND[2], 3))
    for key in sorted(moved):
        r, o = rows.get(key), old_rows.get(key)
        if r is None or o is None:
            problems.append(f'leg {key[0]} seq {key[1]} is gone')
            continue
        if xyz(r) != want:
            problems.append(f'leg {key[0]} seq {key[1]} stands at {xyz(r)}, not {want}')
        if shape(r)[:2] + shape(r)[3:] != shape(o)[:2] + shape(o)[3:]:
            problems.append(f'leg {key[0]} seq {key[1]} changes more than its point: {shape(r)} vs {shape(o)}')
    for q in (172, 173, 174):   # group 24 keeps its own stand at 3646 -3114
        r = rows.get((0, q))
        if r is None or xyz(r) != (3646.0, -3114.0, 134.94):
            problems.append(f'leg 0 seq {q} (group 24) moved off 3646 -3114 134.94: {None if r is None else xyz(r)}')
    here = {k: shape(v) for k, v in rows.items() if k not in moved}
    before = {k: shape(v) for k, v in old_rows.items() if k not in moved}
    if here != before:
        diff = sorted(set(here) ^ set(before) | {k for k in here if k in before and here[k] != before[k]})[:6]
        problems.append(f'the file changes rows other than leg 0 seq {sorted(k[1] for k in moved)}: {diff}')
    unit_shape = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                            round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])
    if [unit_shape(u) for u in units] != [unit_shape(u) for u in old_units]:
        problems.append('the file changes a unit row')
    # 2. the point is a corner of the walk hop into the hall (no mesh edit: the hop already walks it)
    corner = _sl_hops().get(SL_MOUTH_HOP)
    if corner is None:
        problems.append(f'walk hop {SL_MOUTH_HOP} is missing from the hops file')
    elif not any(math.dist(SL_MOUTH_STAND, p) <= 0.05 for p in corner[3]):
        problems.append(f'the new stand {SL_MOUTH_STAND} is no corner of walk hop {SL_MOUTH_HOP} {corner[3]}')
    # 3. the stand's clearance, with the east mouth pull dead: the pair in shot, every other living unit and both group-24 lanes clear
    p0 = SL_MOUTH_STAND
    spawns, paths = P.read_spawns(329)
    spawns = [s for s in spawns if s['guid'] < SL_POOL_GUID]
    hostile = [s for s in spawns if s['entry'] not in SL_NEUTRAL]
    by_guid = {s['guid']: s for s in spawns}
    owner, per_row = PC.owners_of(units, hostile, paths, 15.0)
    dead = set(per_row.get(SL_MOUTH_MOUTH, []))
    own = set(per_row.get(SL_MOUTH_PULL, []))
    if len(own) != 4:
        problems.append(f'leg 0 seq 167 owns {len(own)} units, not the pair of pairs')
    flat = lambda s: math.hypot(p0[0] - s['x'], p0[1] - s['y'])
    living = [s for s in hostile
              if s['guid'] not in dead and abs(s['z'] - p0[2]) <= 8.0 and (owner.get(s['guid']) is None or owner[s['guid']] > (0, 166))]
    mouth_dist = sorted((flat(by_guid[g]), g) for g in dead if g in by_guid)
    if mouth_dist:
        print(f'stratholme_live mouth stand: the dead east mouth\'s nearest unit {mouth_dist[0][1]} '
              f'at {mouth_dist[0][0]:.1f} yd')
    else:
        problems.append('the east mouth pull owns no spawn')
    near = sorted((flat(s), s['guid'], s['entry']) for s in living)
    if not near:
        problems.append('no living unit is near the new stand')
    else:
        d, guid, entry = near[0]
        where = " (the pull's own)" if guid in own else " (not the pull's)"
        print(f'stratholme_live mouth stand: nearest living unit {entry} {guid} at {d:.1f} yd{where}')
        if guid not in own or not SL_SHOT[0] <= d <= SL_SHOT[1]:
            problems.append(f'the new stand is {d:.1f} yd from the nearest living unit {entry} {guid} '
                            f'(want one of the pull\'s own at {SL_SHOT[0]:.0f}-{SL_SHOT[1]:.0f} yd)')
        if guid != SL_MOUTH_TARGET:
            problems.append(f'the nearest unit of leg 0 seq 167 is {guid}, not {SL_MOUTH_TARGET}')
        for d, guid, entry in near[1:]:
            if d <= 60.0:
                print(f'stratholme_live mouth stand: other living unit {entry} {guid} at {d:.1f} yd')
            if d < SL_OTHER_CLEAR:
                problems.append(f'the new stand is {d:.1f} yd from the living {entry} {guid} '
                                f'(want {SL_OTHER_CLEAR:.0f} or more)')
        print(f'stratholme_live mouth stand: {sum(1 for d, _g, _e in near[1:] if d > 60.0)} other living units '
              'are 60 yd or more away')
    for pid in SL_MOUTH_LANES:
        d = min(PC._seg_point_z(p0, a, b, 8.0) for a, b in PC._segments(paths[pid], closed=True))
        print(f'stratholme_live mouth stand: group-24 lane {pid} at {d:.1f} yd')
        if d < SL_MOUTH_LANE_CLEAR:
            problems.append(f'the new stand is {d:.1f} yd from the group-24 lane {pid} '
                            f'(want {SL_MOUTH_LANE_CLEAR:.0f} or more)')
    # 4. plan_clearance: no error on the moved rows and none added
    named = lambda errs: sorted(e for e in errs if re.match(r'leg 0 seq (?:164|165|166|167)\b', e))
    for label, scope in (('whole plan', None), ('leg 0 seq 160-176', PC.scope_rows((0, 160, 176)))):
        kw = {} if scope is None else {'scope': scope}
        was = PC.clearance_errors(old_rows, old_units, 329, **kw)
        after = PC.clearance_errors(rows, units, 329, **kw)
        print(f'stratholme_live mouth stand clearance ({label}): {len(was)} errors before, {len(after)} after')
        if len(after) > len(was):
            problems.append(f'plan_clearance errors grow on the {label}: {len(was)} -> {len(after)}')
        for e in named(after):
            if e not in named(was):
                problems.append(f'plan_clearance on a moved row: {e}')
    # 5. three UPDATEs keyed by plan, leg and seq only, and idempotent (also on the plan without the file)
    mig = os.path.join(ROOT, 'sql', 'world', STRAT_LIVE_MOUTH_STAND_FIX)
    if not os.path.exists(mig):
        return [f'{STRAT_LIVE_MOUTH_STAND_FIX} is missing'] + problems
    text = open(mig, encoding='utf-8').read()
    head = None
    for line in text.splitlines():
        if line.startswith('-- stratholme_live: map '):
            head = line
    mm = re.match(r'-- stratholme_live: map (\d+), (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows', head or '')
    if not mm or tuple(int(x) for x in mm.groups()) != (329,) + counts:
        problems.append(f'the header {head!r} does not say the final plan counts {(329,) + counts}')
    if 'never edit this file once applied; add a newer migration' not in text:
        problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} does not say how it is edited once applied')
    updates = re.findall(r"\bUPDATE\s+`?ai_dungeon_step`?\s+SET\s+(.*?)\bWHERE\s+(.*?);", text, re.S)
    if len(updates) != len(SL_MOUTH_ROWS):
        problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} must be {len(SL_MOUTH_ROWS)} UPDATEs, has {len(updates)}')
    seqs = []
    for set_part, where_part in updates:
        if re.fullmatch(r"\s*`x`\s*=\s*3652\.000,\s*`y`\s*=\s*-3106\.400,\s*`z`\s*=\s*134\.140\s*", set_part) is None:
            problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} sets {set_part.strip()}, not the three coordinates')
        mw = re.fullmatch(r"\s*`plan`\s*=\s*'stratholme_live'\s+AND\s+`leg`\s*=\s*0\s+AND\s+`seq`\s*=\s*(\d+)\s*", where_part)
        if mw is None:
            problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} keys a row by {where_part.strip()}, not only by plan, leg and seq')
        else:
            seqs.append(int(mw.group(1)))
    if sorted(seqs) != sorted(SL_MOUTH_ROWS):
        problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} updates leg 0 seq {sorted(seqs)}, not {list(SL_MOUTH_ROWS)}')
    again_rows, again_units = apply_migration(rows, units, text, 'stratholme_live', source=STRAT_LIVE_MOUTH_STAND_FIX)
    if again_rows != rows or again_units != units:
        problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} is not idempotent (running it twice changes the rows)')
    box_rows, box_units = apply_migration(old_rows, old_units, text, 'stratholme_live', source=STRAT_LIVE_MOUTH_STAND_FIX)
    if box_rows != rows or box_units != units:
        diff = sorted(set(box_rows) ^ set(rows) | {k for k in box_rows if k in rows and box_rows[k] != rows[k]})[:6]
        problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} on the plan without it (the box state) writes other rows: {diff}')
    again_rows, again_units = apply_migration(box_rows, box_units, text, 'stratholme_live', source=STRAT_LIVE_MOUTH_STAND_FIX)
    if again_rows != box_rows or again_units != box_units:
        problems.append(f'{STRAT_LIVE_MOUTH_STAND_FIX} is not idempotent on the plan without it (the box state)')
    return problems


# TBF #1001: the first live Dire Maul (north) run (5 bots, level 60, 2026-12-07): leg 0's opening, the pack of step 20 and the
# off-mesh point of step 45.
DMN_BASE = '2026_11_23_14_tortoisebots_plan_dire_maul_north.sql'
DMN_FIX = '2026_12_09_00_tortoisebots_plan_dire_maul_north_live1.sql'
DMN_ENTRANCE_FIX = '2026_12_10_08_tortoisebots_plan_dire_maul_north_entrance.sql'
DMN_ENTRANCE = (254.920, -19.463, -2.560)  # the areatrigger 3189 landing: where the run teleports the party to step 0
DMN_ENTRANCE_MIN_YD = 40.0                 # step 0 stays this far (3D) from every unit of the plan: no pack at the start
DMN_MESH_POINTS = os.path.join(ROOT, 'data', 'dire-maul-north-mesh-points.tsv')
DMN_MESH_MAX_YD = 5.0         # the run refuses a move whose path ends farther than this from its point (off-mesh)
DMN_SNAPPED_MAX_YD = 0.5      # a point this migration snapped is on the mesh
DMN_REST_FULL = 1048576       # ai::kPlanFlagRestFull
DMN_STAND_PULL = 8192         # ai::kPlanFlagStandPull
DMN_HALL_Z = -15.0            # the hall floor (z about -25) lies a storey under the entrance floor (z about -3.9)
DMN_CLEAR_YD = 25.0           # the opening's walk stays this far (3D) from every hall point not pulled yet (the 20 yd aggro ring
                              # of level 58-61 elites, 5 yd of margin)
DMN_REST_WALK_YD = 12.0       # a patrol whose loop passes this close (flat, one floor) to a rest row must be pulled before it
DMN_LANE_PATH = 801972290     # the long-loop Brute 20197229's loop: the whole entrance corridor
DMN_BRUTE_C = (300.498, 10.813)  # its node 16, where the corridor Brute's pull row sits
DMN_RAMP_STAND = (326.5, 9.5, -13.1)  # the north ramp stand both Mastiff patrol packs are shot from
DMN_P1_PATH = 801348020       # the entrance corridor's patrolling Brute (pull group 6, "step 20" of the run's 1-based count)
DMN_STAND_MIN_YD = 22.0       # a stand is no closer than this to the pack's spawns (aggro ring; the Dire Maul East bar)
DMN_PATROL_STAND_MIN_YD = 25.0  # ... and to any segment of a patrolling pack's loop (the pack spreads about 5 yd off its lane)
DMN_STAND_MAX_YD = 29.0       # ... and inside a ranged pull's shot less its margin
DMN_G2_CENTRE = (470.5, 56.98)
DMN_MAX_MOVE_HOP_YD = 60.0    # a move-to-move hop over this is a load warning of the plan loader
# plan_clearance on dev grew after this plan's live run (#1004 round 5+): the stand-fallback walk to the pull's own point, the
# lane/unit joiner rule and exact lane geometry now report risks the plan was never built against. The rows are the live run's;
# the count is a ratchet: the plan may not add a helper finding.
DMN_CLEARANCE_ERR_BASELINE = 100
DMN_COURTYARD_FIX = '2026_12_11_67_tortoisebots_plan_dire_maul_north_courtyard_stands.sql'
DMN_G8_NEW_STAND = (420.0, 322.0, 15.238)  # the probed mesh point; the courtyard floor (z 11.24) ends at y 317.6
DMN_G16_STAND = (385.0, 168.0, 2.9)
DMN_PATROLS_BEFORE_G8_FIX = '2026_12_11_74_tortoisebots_plan_dire_maul_north_patrols_before_group8.sql'
DMN_G11_BRUTE = 20134835       # Brute on courtyard lane 801348350, shot from the group 8 ledge stand at seq 22
DMN_G14_BRUTE = 20134821       # Brute on courtyard lane 801348210, shot from the same stand at seq 24
DMN_G11_LANE = 801348350
DMN_G14_LANE = 801348210
DMN_G8_LANE = 802016170        # the lane of group 8's own patroller: exempt at group 8's stand pull
DMN_G11_PULL = (417.936, 301.971, 11.209)
DMN_G14_PULL = (421.079, 298.05, 11.199)
DMN_KROM_6_7_STAND = (512.0, 559.0, 28.0)
DMN_KING_LANE = 800843790      # King Gordok's spawn path: a boss's static path, not a patrol (flagged before this fix too)
DMN_KROMCRUSH_RESTS_FIX = '2026_12_12_86_tortoisebots_plan_dire_maul_north_kromcrush_rests.sql'
DMN_KROM_6_7_REST = (540.533, 541.333, 29.638)  # the seq 10 walk point: rest before groups 6+7
DMN_KROM_G9_STAND = (533.36, 482.79, 29.82)     # the old seq 17 walk point: group 9's stand
DMN_KROM_G9_REST = (500.0, 485.867, 29.638)     # the old seq 16 walk point: rest before group 9
DMN_KROM_REST_MIN_YD = 35.0     # a rest point this far (flat, one floor) from every pack unit and patrol lane still alive
DMN_KROM_WALK_MIN_YD = 25.0     # the walks into and out of a rest stay this far (3D) from every living unit and lane
DMN_RAMP_PATROLS_FIRST_FIX = '2026_12_12_87_tortoisebots_plan_dire_maul_north_ramp_patrols_first.sql'
DMN_RAMP_S1 = (414.0, 336.5, 2.97)     # the lower north corridor stand, east of the ramp foot (the probe's mesh z)
DMN_RAMP_S2A = (393.25, 330.0, 5.57)   # the ramp stand for the first ledge-edge Brute
DMN_RAMP_S2B = (393.3, 324.0, 8.17)    # the ramp stand for the three other ledge-edge Brutes
DMN_RAMP_FENGUS_LANE = 800843790       # Guard Fengus's lane: over the ramp and down the north corridor
DMN_RAMP_MAGELORD_LANE = 802016980     # the ramp Mage-Lord's lane, 6.5 yd from the ramp walk
DMN_RAMP_EDGE_LANES = (801348350, 801348210, 802016150, 802016170)   # the four ledge-edge Brutes' lanes
DMN_RAMP_PATROL_FLAGS = 16785408       # kPlanFlagStandPull | kPlanFlagStandPullNoWalk
DMN_RAMP_CLEAR_YD = 25.0               # every walk and stand stays this far (3D, one floor) from living units and lanes
DMN_RAMP_PATROL_SEQS = (17, 19, 24, 26, 28, 30)   # the six patroller stand pulls before the group 8 walk
DMN_RAMP_STANDS_SIGHT_FIX = '2026_12_12_89_tortoisebots_plan_dire_maul_north_ramp_stands_sight.sql'
DMN_RAMP_STAND_T = (393.333, 320.0, 9.905)   # the zero-off move point 1.7 yd above S2b that sees the y 296-298 edge
# each stand pull's own lane and the least distance its stand keeps from it: S2b closes to 19.2 yd for the Brute 20134835, T
# stands 21.8 / 23.7 / 23.1 yd from the lanes of the three others
DMN_RAMP_STAND_SIGHT_YD = {24: (801348350, 19.0), 26: (801348210, 21.5), 28: (802016150, 23.0), 30: (802016170, 23.0)}
DMN_RAMP_STAND_OTHER_YD = 23.0   # every other living edge lane stays this far from the stand of the pull
DMN_RAMP_STAND_UNIT_YD = 25.0    # and every living pack unit this far (group 8's pack is 44+ yd away)
DMN_RAMP_RESTS_FIX = '2026_12_12_94_tortoisebots_plan_dire_maul_north_ramp_rests.sql'
DMN_RAMP_RESTS = (25, 29, 33)    # the three rests at S2b before the ledge-edge Brutes the plan still has to pull
DMN_RAMP_REST_SEQS = {27: 20134821, 31: 20201615, 35: 20201617}   # each stand pull after a rest and its Brute


def dmn_apply(rows, units, text):
    """The plan's step and unit rows after the migration: its leg DELETEs, its INSERTs and its UPDATE of one move row's z."""
    table = P.parse_sql(text)
    rows = {k: dict(v) for k, v in rows.items()}
    units = [dict(u) for u in units]
    for m in re.finditer(r"DELETE FROM `(ai_dungeon_step|ai_dungeon_step_unit)` WHERE `plan` = 'dire_maul_north' AND "
                         r"`leg` = (\d+);", text):
        leg = int(m.group(2))
        if m.group(1) == 'ai_dungeon_step':
            rows = {k: v for k, v in rows.items() if k[0] != leg}
        else:
            units = [u for u in units if int(u['leg']) != leg]
    for s in table.get('ai_dungeon_step', (None, []))[1]:
        rows[(int(s['leg']), int(s['seq']))] = dict(s)
    units += [dict(u) for u in table.get('ai_dungeon_step_unit', (None, []))[1]]
    for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `x` = ([-\d.]+), `y` = ([-\d.]+), `z` = ([-\d.]+)\s+WHERE "
                         r"`plan` = 'dire_maul_north' AND `leg` = (\d+) AND `seq` = (\d+) AND `kind` = '(\w+)';", text):
        row = rows.get((int(m.group(4)), int(m.group(5))))
        if row is not None:
            assert row['kind'] == m.group(6)
            row['x'], row['y'], row['z'] = m.group(1), m.group(2), m.group(3)
    return rows, units


def dmn_final_rows(fix=DMN_FIX):
    """(rows, units) of dire_maul_north: the plan file, then the live-run migration `fix` when it exists on the tree."""
    table = read_plan(os.path.join(ROOT, 'sql', 'world', DMN_BASE))
    rows = {(int(s['leg']), int(s['seq'])): dict(s) for s in table['ai_dungeon_step'][1]}
    units = [dict(u) for u in table['ai_dungeon_step_unit'][1]]
    path = os.path.join(ROOT, 'sql', 'world', fix) if fix else None
    if path and os.path.exists(path):
        rows, units = dmn_apply(rows, units, open(path, encoding='utf-8').read())
    return rows, units


def dmn_xyz(row):
    return (float(row['x']), float(row['y']), float(row['z']))


def dmn_walk_samples(a, b, step=1.0):
    """Points every `step` yd along the straight hop a-b (3D, z interpolated)."""
    n = max(1, int(math.ceil(math.dist(a, b) / step)))
    return [tuple(ai + (bi - ai) * i / n for ai, bi in zip(a, b)) for i in range(n + 1)]


def dmn_flat_near(point, targets, dz=8.0):
    """(distance, target) of the nearest target on the same floor as `point` (flat distance), or (inf, None)."""
    best = (float('inf'), None)
    for t in targets:
        if abs(t[2] - point[2]) <= dz:
            d = math.dist(point[:2], t[:2])
            if d < best[0]:
                best = (d, t)
    return best


def dmn_loop_points(nodes):
    """A patrol loop as points: every yd along every segment, the last node joined to the first (a loop path walks back)."""
    ring = list(nodes) + [nodes[0]] if len(nodes) > 2 else list(nodes)
    out = []
    for a, b in zip(ring, ring[1:]):
        out += dmn_walk_samples(a, b)
    return out or list(nodes)


def dmn_pack_points(units, spawns, paths, leg, seq):
    """(the pack's own points, [path ids]): its unit rows' positions plus every node of the loop a unit's spawn walks."""
    pts, ids = [], set()
    for u in units:
        if int(u['leg']) != leg or int(u['seq']) != seq:
            continue
        pt = (float(u['x']), float(u['y']), float(u['z']))
        pts.append(pt)
        for sp in spawns:
            if sp['path'] and sp['entry'] == int(u['entry']) and math.dist(pt, (sp['x'], sp['y'], sp['z'])) < 0.05:
                ids.add(sp['path'])
                pts += dmn_loop_points(paths[sp['path']])
    return pts, sorted(ids)


DMN_CLEARANCE_WAIVE = {
    # leg 0 seq 1 is pull group 0, the fight at the party's arrival: the plan's start point 293.43 22.68 is the instance's entry and the
    # group's own pack stands 12 yd from it, so the corridor Brute's loop 801972290 (9.8 yd from the entry) cannot be kept off it; the
    # floor holds the walk where it is
    (0, 1, 'lane', 801972290): (9.5, 'the arrival fight at the instance entry, 9.8 yd from the corridor Brute loop'),
}


def dmn_clearance_problems(rows, units):
    """plan_clearance.clearance_errors (the shared check, TBF #1026) over leg 0 of dire_maul_north: every walk (a plain pull's walk
    into the pack too) stays 10 yd, every rest and every stand 25 yd from every living pack and patrol lane at its row, except one
    waiver with a floor (DMN_CLEARANCE_WAIVE). No look-ahead: the helper already keeps every unowned lane alive for the whole
    plan, so a walk is not let off a lane or pack that a later row pulls (the corridor Brute's pull is seq 3; a plain pull of
    group 1 before it walked 7.0 yd from its loop). The helper grew after the live run's build (see DMN_CLEARANCE_ERR_BASELINE):
    its new findings are a ratchet count, not zero."""
    errors = PC.clearance_errors(rows, units, 429, scope=lambda q: q[0] == 0, waive=DMN_CLEARANCE_WAIVE)
    if len(errors) > DMN_CLEARANCE_ERR_BASELINE:
        return ([f'plan_clearance finds {len(errors)} errors on leg 0, more than the {DMN_CLEARANCE_ERR_BASELINE} the plan was built '
                 'against (the dev helper adds the stand-fallback walk and the lane joiner rule)'] + errors[:10])
    return []


def dmn_opening_problems(rows, units):
    """Leg 0 before pull group 2 (the first pack on the upper floor east): the hall under the entrance is cleared from stands, the
    two patrolling Mastiff packs (pull groups 3 and 10) first, then pull groups 16 and 18, and pull group 6 (the entrance
    corridor's patrolling Brute) is pulled from a stand before the walk leaves the entrance.

    The walk (every move row, and every hop between two move rows sampled each yard) stays DMN_CLEAR_YD in 3D from every
    hall point and from Guard Mol'dar that is not pulled yet; a stand is DMN_STAND_MIN_YD (flat) to DMN_STAND_MAX_YD (3D)
    from the pack it pulls and DMN_CLEAR_YD (3D) from every other hall point not pulled yet."""
    errors = []
    spawns, paths = P.read_spawns(429)
    leg0 = sorted((k[1], r) for k, r in rows.items() if k[0] == 0)
    by_seq = dict(leg0)
    g2 = next((seq for seq, r in leg0 if r['kind'] == 'pull' and
               math.dist((float(r['x']), float(r['y'])), DMN_G2_CENTRE) < 0.1), None)
    if g2 is None:
        return ['leg 0 has no pull row at pull group 2 (470.5 56.98)']
    # the hall's packs (every pull or boss row with a unit on the hall floor or a hall loop) and where each is pulled
    hall, patrol = {}, set()
    for seq, r in leg0:
        if r['kind'] not in ('pull', 'boss'):
            continue
        pts, ids = dmn_pack_points(units, spawns, paths, 0, seq)
        pts = [p for p in pts if p[2] < DMN_HALL_Z and 300 <= p[0] <= 440]
        if pts:
            hall[seq] = pts
            if ids:
                patrol.add(seq)

    def standing_for(seq):
        """The pull row a stand row prepares: the next pull row, when it is a stand pull and only rests/moves come between."""
        for nxt in range(seq + 1, len(by_seq)):
            if by_seq[nxt]['kind'] in ('rest', 'move') and dmn_xyz(by_seq[nxt]) == dmn_xyz(by_seq[seq]):
                continue
            return nxt if by_seq[nxt]['kind'] == 'pull' and int(by_seq[nxt]['flags']) & DMN_STAND_PULL else None
        return None

    def pending(after, target=None):
        return [p for seq, pts in hall.items() if seq > after and seq != target for p in pts]

    moves = [(seq, r) for seq, r in leg0 if seq < g2 and r['kind'] == 'move']
    stand_rows = {}
    for seq, r in moves:
        tgt = standing_for(seq)
        if tgt is not None and dmn_xyz(by_seq[tgt - 1]) == dmn_xyz(r) and by_seq[tgt - 1]['kind'] == 'move':
            stand_rows[seq] = tgt
    for seq, r in moves:
        tgt = stand_rows.get(seq)
        others = pending(seq, tgt)
        d = min((math.dist(dmn_xyz(r), p) for p in others), default=float('inf'))
        if d < DMN_CLEAR_YD:
            errors.append(f'leg 0 seq {seq} {dmn_xyz(r)} is {d:.1f} yd (3D) from a hall point not pulled yet (under {DMN_CLEAR_YD:.0f})')
        if tgt is not None and tgt in hall:
            flat = min(math.dist(dmn_xyz(r)[:2], p[:2]) for p in hall[tgt])
            d3 = min(math.dist(dmn_xyz(r), p) for p in hall[tgt])
            floor = DMN_PATROL_STAND_MIN_YD if tgt in patrol else DMN_STAND_MIN_YD
            if flat < floor or d3 > DMN_STAND_MAX_YD:
                errors.append(f'the stand at leg 0 seq {seq} is {flat:.1f} yd flat / {d3:.1f} yd from the pack of seq {tgt} '
                              f'(over {floor:.0f} flat and within {DMN_STAND_MAX_YD:.0f} wanted)')
    for (sa, ra), (sb, rb) in zip(moves, moves[1:]):
        others = pending(sb, stand_rows.get(sb))
        worst = min((math.dist(p, q) for p in dmn_walk_samples(dmn_xyz(ra), dmn_xyz(rb)) for q in others),
                    default=float('inf'))
        if worst < DMN_CLEAR_YD:
            errors.append(f'the hop from leg 0 seq {sa} {dmn_xyz(ra)} to seq {sb} {dmn_xyz(rb)} passes {worst:.1f} yd (3D) from '
                          f'a hall point not pulled yet (under {DMN_CLEAR_YD:.0f})')
    # the hall's packs: the two Mastiff patrols first (a stand pull on their own loop, the stand within the 55 yd the run
    # reads), then pull group 16 (entries 11441,11444) and 18 (13036 at 416.3 22.8), each a stand pull after a rest on its stand
    def is_pull(seq, entries, centre, dist=0.6):
        r = by_seq.get(seq)
        return bool(r and r['kind'] == 'pull' and str(r['entries']) == entries and
                    math.dist((float(r['x']), float(r['y'])), centre) < dist)
    packs = {}
    for seq, r in leg0:
        if r['kind'] != 'pull':
            continue
        _, ids = dmn_pack_points(units, spawns, paths, 0, seq)
        if 801890540 in ids:
            packs['pull group 3 (Mastiff patrol)'] = seq
        if 801894480 in ids:
            packs['pull group 10 (Mastiff patrol)'] = seq
        if is_pull(seq, '11441,11444', (365.8, 27.11), 4.0):
            packs['pull group 16'] = seq
        if is_pull(seq, '13036', (416.3, 22.83)):
            packs['pull group 18'] = seq
    for name in ('pull group 3 (Mastiff patrol)', 'pull group 10 (Mastiff patrol)', 'pull group 16', 'pull group 18'):
        seq = packs.get(name)
        if seq is None:
            errors.append(f'leg 0 has no pull row for {name}')
            continue
        r = by_seq[seq]
        if seq > g2:
            errors.append(f'{name} is pulled after pull group 2 (leg 0 seq {seq}): the walk crosses the hall before it')
        if int(r['flags']) & DMN_STAND_PULL == 0:
            errors.append(f'{name} (leg 0 seq {seq}) is not a stand pull (flag 8192)')
        stand, rest = by_seq.get(seq - 1), by_seq.get(seq - 2)
        if not stand or stand['kind'] != 'move':
            errors.append(f'{name} has no move row right before it (its stand)')
        elif not rest or rest['kind'] != 'rest' or not int(rest['flags']) & DMN_REST_FULL or dmn_xyz(rest) != dmn_xyz(stand):
            errors.append(f'{name} has no rest-to-full row on its stand before it')
        elif math.dist(dmn_xyz(stand)[:2], (float(r['x']), float(r['y']))) > 55.0:
            errors.append(f'the centre of {name} is over 55 yd from its stand (the run reads a stand pull row within 60)')
        if 'Mastiff' in name:
            if not stand or dmn_xyz(stand) != DMN_RAMP_STAND or int(r['flags']) & DMN_STAND_PULL == 0:
                errors.append(f'{name} is not a stand pull (8192) from the ramp stand {DMN_RAMP_STAND} (no walk into the hall)')
            _, ids = dmn_pack_points(units, spawns, paths, 0, seq)
            loop = paths[ids[0]] if ids else []
            if not loop or min(math.dist((float(r['x']), float(r['y'])), n[:2]) for n in loop) > 0.5:
                errors.append(f'the centre of {name} is not on a node of its own loop')
    if len(packs) == 4:
        order = [packs['pull group 3 (Mastiff patrol)'], packs['pull group 10 (Mastiff patrol)']]
        if max(order) > min(packs['pull group 16'], packs['pull group 18']):
            errors.append('a Mastiff patrol pack is pulled after pull group 16 or 18: the patrols come first')
        if packs['pull group 16'] > packs['pull group 18']:
            errors.append('pull group 16 is pulled after pull group 18')
    # pull group 6: the patrolling Brute of the loop 801348020 is the pack of "step 20" (1-based) of the run
    loop = dmn_loop_points(paths[DMN_P1_PATH])
    pulls = [(seq, r) for seq, r in leg0 if r['kind'] == 'pull']
    g6 = [(seq, r) for seq, r in pulls if str(r['entries']) == '11441' and
          math.dist((float(r['x']), float(r['y'])), (310.69, -12.72)) < 0.1]
    if len(g6) != 1:
        return errors + [f'leg 0 has {len(g6)} pull rows at 310.69 -12.72 (pull group 6), not one']
    seq6, row6 = g6[0]
    # the corridor Brute 20197229 (leg 1's old pull group 18: it and two Mastiffs walk the loop 801972290 over the entrance rests) is the
    # second pull (after the arrival group 0, before pull group 1 that stands on its lane), a stand pull from the entrance stand BEFORE
    # the first rest; pull group 6 is the fourth
    brutes = [(seq, r) for seq, r in pulls if math.dist((float(r['x']), float(r['y'])), DMN_BRUTE_C) < 0.1]
    if len(brutes) != 1 or [seq for seq, _ in pulls].index(brutes[0][0]) != 1:
        errors.append('leg 0 pull number 2 is not the one pull row on the corridor Brute\'s loop node 300.498 10.813 (20197229)')
        seq_brute = -1
    else:
        seq_brute = brutes[0][0]
        if int(brutes[0][1]['flags']) & DMN_STAND_PULL == 0:
            errors.append('the pull row of the corridor Brute 20197229 is not a stand pull (flag 8192)')
        if any(r['kind'] == 'rest' for seq, r in leg0 if seq < seq_brute):
            errors.append('a rest row comes before the pull of the corridor Brute 20197229 (its loop walks over the rests)')
        _, ids = dmn_pack_points(units, spawns, paths, 0, seq_brute)
        if DMN_LANE_PATH not in ids:
            errors.append('the unit rows of the corridor Brute pull are not the formation of the loop 801972290')
    if [seq for seq, _ in pulls].index(seq6) != 3:
        errors.append(f'pull group 6 is leg 0 pull number {[s for s, _ in pulls].index(seq6) + 1}, not the fourth '
                      '(after group 0, the corridor Brute and group 1): it joins the opening and holds the wipe-return points')
    if int(row6['flags']) & DMN_STAND_PULL == 0:
        errors.append('pull group 6 is not a stand pull (flag 8192)')
    stand = rows.get((0, seq6 - 1))
    if stand is None or stand['kind'] != 'move':
        errors.append('pull group 6 has no move row right before it (its stand)')
    else:
        near = min(math.dist(dmn_xyz(stand)[:2], n[:2]) for n in loop)
        if not DMN_STAND_MIN_YD <= near <= DMN_STAND_MAX_YD:
            errors.append(f'the stand of pull group 6 is {near:.1f} yd from its patrol loop '
                          f'({DMN_STAND_MIN_YD:.0f}-{DMN_STAND_MAX_YD:.0f} wanted: outside aggro, inside the shot)')
        rest = rows.get((0, seq6 - 2))
        if rest is None or rest['kind'] != 'rest' or int(rest['flags']) & DMN_REST_FULL == 0 or \
                dmn_xyz(rest) != dmn_xyz(stand):
            errors.append('the stand of pull group 6 has no rest-to-full row on it before it')
    # every patrol whose loop passes within DMN_REST_WALK_YD (flat, one floor) of a rest row before pull group 2 is a plan pull,
    # a stand pull with its own unit rows, pulled before that rest (the long-loop Brute 20197229 walks the whole entrance corridor)
    for sp in spawns:
        if not sp['path'] or sp['path'] not in paths:
            continue
        sp_loop = dmn_loop_points(paths[sp['path']])
        for seq, r in leg0:
            if seq >= g2 or r['kind'] != 'rest':
                continue
            d, _ = dmn_flat_near(dmn_xyz(r), sp_loop)
            if d > DMN_REST_WALK_YD:
                continue
            owner = [pseq for pseq, pr in leg0 if pr['kind'] == 'pull' and any(
                int(u['leg']) == 0 and int(u['seq']) == pseq and int(u['entry']) == sp['entry'] and
                math.dist((float(u['x']), float(u['y']), float(u['z'])), (sp['x'], sp['y'], sp['z'])) < 0.05 for u in units)]
            if not owner or min(owner) > seq:
                errors.append(f"leg 0 seq {seq} (a rest) is {d:.1f} yd from the loop {sp['path']} of the patroller "
                              f"{sp['guid']} ({sp['entry']}), which no pull row before it owns")
            elif int(by_seq[min(owner)]['flags']) & DMN_STAND_PULL == 0:
                errors.append(f"the pull row of the patroller {sp['guid']} (leg 0 seq {min(owner)}) is not a stand pull")
    # every row before pull group 6 (but its stand) stays 30 yd from the loop
    for seq, r in leg0:
        if seq >= seq6 - 1:
            break
        if r["kind"] not in ("move", "pull") or seq <= seq_brute:
            continue
        d, n = dmn_flat_near(dmn_xyz(r), loop)
        if d < 30.0:
            errors.append(f'leg 0 seq {seq} {dmn_xyz(r)} is {d:.1f} yd from the patrol loop of pull group 6 and comes '
                          'before it is pulled')
    return errors


def dmn_mesh_probe():
    probe = []
    if not os.path.exists(DMN_MESH_POINTS):
        return None
    for line in open(DMN_MESH_POINTS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        probe.append((kind, (float(x), float(y), float(z)), float(off)))
    return probe


def test_dire_maul_north_live_fix(fix=DMN_FIX):
    """Issue #1001: Dire Maul (north), the first live run (stopped at step 45).

    * Leg 0's opening no longer walks the hall under the entrance before its packs are pulled: the two patrolling Mastiff packs
      (pull groups 3 and 10), pull group 16 and pull group 18 are stand pulls (a rest to full on the stand first) in that order
      before pull group 2, the walk and every stand stay 25 yd (3D) from every hall point not pulled yet, and a stand is
      22+ yd (flat) and at most 29 yd from the pack it pulls (outside aggro, inside the ranged shot).
    * Pull group 6 (the Brute of the entrance corridor's loop, "step 20" of the run's count) is the third pull, a stand pull 22-29 yd
      off its loop after a rest, and nothing before it comes within 30 yd of the loop.
    * Every move row of the final plan is on the mesh: the offline probe's list (forever/data/dire-maul-north-mesh-points.tsv:
      the planner's nearest walkable point within 4 yd round and 6 yd up and down) holds every move point within 5 yd, and the
      three points the migration snapped (leg 0's 361.59 -18.69, the foot of the north ramp, leg 4 seq 7) within 0.5 yd.
    * The migration only rewrites leg 0 and one row of leg 4, keeps every unit row and every pull (no pack lost, none twice), is
      idempotent, and keeps every move-to-move hop of leg 0 within 60 yd."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', fix)
    if not os.path.exists(path):
        problems.append(f'{fix} is missing: the opening still walks the hall and step 45 is off the mesh')
    text = open(path, encoding='utf-8').read() if os.path.exists(path) else ''
    base_rows, base_units = dmn_final_rows(fix=None)
    rows, units = dmn_final_rows(fix)
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(2) not in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
            problems.append(f'the migration touches {m.group(2)}')
    if set(re.findall(r"WHERE `plan` = '(\w+)'", text)) - {'dire_maul_north'}:
        problems.append('the migration names another plan')
    if text and set(re.findall(r"`leg` = (\d+)", text)) != {'0', '1', '4'}:
        problems.append('the migration names legs other than 0, 1 and 4')
    if text and dmn_apply(rows, units, text) != (rows, units):
        problems.append('the migration is not idempotent (applied twice it differs)')
    # (1) the rows: legs 2, 3 and 4 (but its snapped row) unchanged, leg 0 numbered 0.., packs kept.
    for k, r in base_rows.items():
        if k[0] not in (0, 1) and k != (4, 7) and rows.get(k) != r:
            problems.append(f'leg {k[0]} seq {k[1]} is changed')
    # leg 1 only loses its pull group 18 (the corridor Brute's formation, leg 1 seq 36), which moves to leg 0; the rest keeps its order
    leg1 = lambda rs: [(r['kind'], round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3), str(r['entries']))
                       for k, r in sorted(rs.items()) if k[0] == 1]
    old1 = leg1(base_rows)
    if text and leg1(rows) != old1[:36] + old1[37:]:
        problems.append('leg 1 is not its old rows without seq 36 (pull group 18)')
    leg0 = sorted(k[1] for k in rows if k[0] == 0)
    if leg0 != list(range(len(leg0))):
        problems.append('leg 0 seq is not 0..n-1')
    if sum(1 for r in rows.values() if r['kind'] == 'pull') != 71:
        problems.append('the plan does not have 71 pull rows')

    def unit_key(u):
        return (int(u['entry']), round(float(u['x']), 2), round(float(u['y']), 2), round(float(u['z']), 2), u['role'])
    if sorted(map(unit_key, units)) != sorted(map(unit_key, base_units)) or len(units) != 244:
        problems.append('the unit rows are not the plan\'s 244 (a pack was lost or doubled)')
    owners = {}
    for u in units:
        owners.setdefault(unit_key(u), set()).add((int(u['leg']), int(u['seq'])))
    if any(len(v) > 1 for v in owners.values()):
        problems.append('the unit row of one spawn stands on two pull rows')
    for u in units:
        if (int(u['leg']), int(u['seq'])) not in rows or rows[(int(u['leg']), int(u['seq']))]['kind'] not in ('pull', 'boss'):
            problems.append(f"unit row of leg {u['leg']} seq {u['seq']} is not on a pull or boss row")
            break
    moves0 = sorted((s, r) for (leg, s), r in rows.items() if leg == 0 and r['kind'] == 'move')
    for (sa, ra), (sb, rb) in zip(moves0, moves0[1:]):
        if sb == sa + 1 and math.dist(dmn_xyz(ra), dmn_xyz(rb)) > DMN_MAX_MOVE_HOP_YD:
            problems.append(f'leg 0 seq {sa} to {sb} is {math.dist(dmn_xyz(ra), dmn_xyz(rb)):.0f} yd (over {DMN_MAX_MOVE_HOP_YD:.0f})')
    # (2) the opening and pull group 6.
    problems += dmn_opening_problems(rows, units)
    problems += dmn_clearance_problems(rows, units)
    # (3) the mesh list: the final plan (the entrance migration moves leg 0 seq 0).
    final_rows, _final_units = final_plan('dire_maul_north', skip=('courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_stands_sight'))
    probe = dmn_mesh_probe()
    if probe is None:
        problems.append('forever/data/dire-maul-north-mesh-points.tsv is missing')
    else:
        missing = []
        for k, r in sorted((k, r) for k, r in final_rows.items() if r['kind'] in ('move', 'move_direct')):
            near = [e for e in probe if e[0] == r['kind'] and all(abs(a - b) <= 0.0015 for a, b in zip(e[1], dmn_xyz(r)))]
            if not near:
                missing.append(k)
                continue
            off = max(e[2] for e in near)
            if off > DMN_MESH_MAX_YD:
                problems.append(f'leg {k[0]} seq {k[1]} {dmn_xyz(r)} is {off:.2f} yd off the mesh (over {DMN_MESH_MAX_YD:.0f})')
        if missing:
            problems.append(f'move rows of the plan whose point is not in the mesh list (probe them and add them): {missing[:8]}')
        for pt in ((361.59, -18.69, -24.98), (341.33, 13.05, -21.03), (800.13, 478.19, 37.51)):
            hit = [e for e in probe if all(abs(a - b) <= 0.0015 for a, b in zip(e[1], pt))]
            used = any(all(abs(a - b) <= 0.0015 for a, b in zip(dmn_xyz(r), pt)) for r in final_rows.values())
            if not used:
                problems.append(f'the snapped point {pt} is not a row of the plan')
            elif not hit or max(e[2] for e in hit) > DMN_SNAPPED_MAX_YD:
                problems.append(f'the snapped point {pt} is not on the mesh list within {DMN_SNAPPED_MAX_YD} yd')
        for pt in ((343.72, 13.05, -15.39), (361.59, -18.69, -19.78), (800.13, 478.19, 33.42)):
            if any(all(abs(a - b) <= 0.0015 for a, b in zip(dmn_xyz(r), pt)) for r in final_rows.values()):
                problems.append(f'the off-mesh point {pt} is still a row of the plan')
    return problems


def test_dire_maul_north_entrance():
    """dmn-r2: the run teleports the party to step 0, so leg 0 seq 0 is the instance entrance (the areatrigger 3189 landing),
    not the spawn of pull group 0's Gordok Brute (the live run dmn-full-1811 landed in that pack and the tank died at t=0).

    * leg 0 seq 0 is 254.920 -19.463 -2.560 and a move row;
    * every other step row and every unit row is the plan without the file;
    * seq 0 is 40 yd or more (3D) from every unit row of the plan;
    * the mesh list's line for (0, 0) is that point, 1.5 yd or less off the mesh;
    * the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_ENTRANCE_FIX)
    if not os.path.exists(path):
        return [f'{DMN_ENTRANCE_FIX} is missing: step 0 is still pull group 0\'s spawn, so the party lands in the pack']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('dire_maul_north_entrance', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_stands_sight'))
    first = rows.get((0, 0))
    if first is None:
        problems.append('the plan has no leg 0 seq 0 row')
    elif first['kind'] != 'move' or dmn_xyz(first) != DMN_ENTRANCE:
        problems.append(f'leg 0 seq 0 is {dmn_xyz(first)} ({first["kind"]}), not the instance entrance {DMN_ENTRANCE} (move)')
    if set(rows) != set(was_rows):
        problems.append('the migration adds or drops step rows')
    moved = sorted(k for k in set(rows) & set(was_rows) if k != (0, 0) and rows[k] != was_rows[k])
    if moved:
        problems.append(f'the migration changes other step rows: {moved[:8]}')
    if units != was_units:
        problems.append('the migration changes unit rows')
    nearest = min((math.dist(DMN_ENTRANCE, dmn_xyz(u)) for u in units), default=float('inf'))
    if nearest < DMN_ENTRANCE_MIN_YD:
        problems.append(f'the entrance is {nearest:.1f} yd from a unit row (under {DMN_ENTRANCE_MIN_YD:.0f}: the party lands in a pack)')
    probe = None
    for line in open(DMN_MESH_POINTS, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        if (int(leg), int(seq)) == (0, 0):
            probe = (kind, (float(x), float(y), float(z)), float(off))
    if probe is None:
        problems.append('the mesh list has no line for leg 0 seq 0 (probe the entrance point)')
    elif probe[0] != 'move' or any(abs(a - b) > 0.0015 for a, b in zip(probe[1], DMN_ENTRANCE)):
        problems.append(f'the mesh list line for leg 0 seq 0 is {probe}, not the entrance point')
    elif probe[2] > 1.5:
        problems.append(f'the entrance point is {probe[2]:.2f} yd off the mesh (over 1.5)')
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_ENTRANCE_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_ENTRANCE_FIX)
    if once != (rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


DMN_STANDS_FIX = '2026_12_10_16_tortoisebots_plan_dire_maul_north_stands.sql'
DMN_MASTIFF_FLOOR_STAND = (337.0, 10.93, -19.4)  # pull group 10's stand: 15.7 yd flat from its loop's node 3, on the loop's floor
DMN_G8_STAND = (413.26, 310.47, 11.24)           # leg 1 seq 21 (unchanged): 23.5-36.7 yd flat from pull group 8's nine units
DMN_G0_STAND = (381.22, 440.898, -5.141)         # leg 2 seq 2: 26.0 yd flat from the Warlock, 22.7 from the Reaver
DMN_G9_STAND = (508.267, 594.933, -25.295)       # leg 2 seq 16: 27.9 / 27.5 yd flat from group 9's two Warlocks
DMN_STANDS = {(0, 10): DMN_MASTIFF_FLOOR_STAND, (1, 21): DMN_G8_STAND, (2, 2): DMN_G0_STAND, (2, 16): DMN_G9_STAND}
DMN_STANDS_CHANGED = {(0, 10), (1, 22), (2, 2), (2, 3), (2, 16), (2, 17)}


def test_dire_maul_north_stands():
    """dmn-full2-2202: four packs of the final plan are pulled from a stand instead of walking into them (steps 11, 89, 119, 132).

    * leg 0's Mastiff patrol (pull group 10, path 801894480) is shot from 337.0 10.93 -19.4, on the loop's floor (15.7 yd flat from
      its node 3) and 25.6 / 28.1 yd flat from pull group 16's Mage-Lords, so its formation comes into sight; leg 1's pull group 8
      and leg 2's pull group 0 are stand pulls from the move row right before them, and leg 2's pull group 9 gets its stand by
      swapping two rows (seq 16 becomes the move at today's seq 17 point, seq 17 becomes the pull that owns seq 16's two Warlocks);
    * every stand is 22 yd (3D) or more from every creature on its floor that no earlier pull row owns, and 22-40 yd flat from each
      unit of the pack it pulls;
    * every other step and every unit row is the plan without the file, the migration is idempotent and its header counts are
      the plan it produces (166 steps: no step added or dropped)."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_STANDS_FIX)
    if not os.path.exists(path):
        return [f'{DMN_STANDS_FIX} is missing: step 11 still stands 12 yd above the Mastiff loop and steps 89, 119 and 132 walk '
                'into their packs']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('north_stands', 'loop_floor', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    # a later file swaps leg 0 seq 11 and 17 (pull group 16 before the Mastiff loop): the assertions about those two rows read the
    # plan without that file, the steps this file writes
    pre_rows, pre_units = final_plan('dire_maul_north', skip=('loop_floor', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    def expect_row(key, **want):
        row = rows.get(key)
        if row is None:
            problems.append(f'leg {key[0]} seq {key[1]} is missing')
            return
        for col, value in want.items():
            if not close(row.get(col), value):
                problems.append(f'leg {key[0]} seq {key[1]} {col} is {row.get(col)!r}, not {value!r}')

    def expect_kept(key, columns):
        was, row = was_rows.get(key), rows.get(key)
        if was is None or row is None:
            return
        for col in was:
            if col not in columns and not close(row.get(col), was.get(col)):
                problems.append(f'leg {key[0]} seq {key[1]} {col} is {row.get(col)!r}, the row it replaces has {was.get(col)!r}')

    # (1) the rows
    expect_row((0, 10), kind='move', x=DMN_MASTIFF_FLOOR_STAND[0], y=DMN_MASTIFF_FLOOR_STAND[1], z=DMN_MASTIFF_FLOOR_STAND[2],
               comment='pull stand (Mastiff loop, near its floor)')
    expect_kept((0, 10), {'x', 'y', 'z', 'comment'})
    expect_row((1, 22), kind='pull', param=30, flags=8192, comment='pull group 8; stand pull from seq 21')
    expect_kept((1, 22), {'param', 'flags', 'comment'})
    expect_row((2, 2), kind='move', x=DMN_G0_STAND[0], y=DMN_G0_STAND[1], z=DMN_G0_STAND[2], comment='pull group 0 stand')
    expect_kept((2, 2), {'x', 'y', 'z', 'comment'})
    expect_row((2, 3), kind='pull', param=30, flags=8192, comment='pull group 0; stand pull from seq 2')
    expect_kept((2, 3), {'param', 'flags', 'comment'})
    expect_row((2, 16), kind='move', entry=0, x=DMN_G9_STAND[0], y=DMN_G9_STAND[1], z=DMN_G9_STAND[2], radius=0, entries='',
               param=0, flags=0, comment='pull group 9 stand')
    expect_kept((2, 16), {'kind', 'entry', 'x', 'y', 'z', 'radius', 'entries', 'param', 'flags', 'comment'})
    expect_row((2, 17), kind='pull', x=482.4, y=603.94, z=-25.32, radius=5.14, entries='11448', param=30, flags=8192,
               comment='pull group 9; stand pull from seq 16')
    expect_kept((2, 17), {'kind', 'x', 'y', 'z', 'radius', 'entries', 'param', 'flags', 'comment'})
    if set(rows) != set(was_rows):
        problems.append('the migration adds or drops step rows')
    changed = {k for k in set(pre_rows) & set(was_rows) if pre_rows[k] != was_rows[k]}
    if changed != DMN_STANDS_CHANGED:
        problems.append(f'the migration changes the step rows {sorted(changed)}, not {sorted(DMN_STANDS_CHANGED)}')
    leg2_16 = sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3),
                      u['role'], u['comment']) for u in units if (int(u['leg']), int(u['seq'])) == (2, 16))
    if leg2_16:
        problems.append(f'leg 2 seq 16 has units left ({leg2_16[:3]}) after it becomes a move row')
    leg2_17 = sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3),
                      u['role'], u['comment']) for u in units if (int(u['leg']), int(u['seq'])) == (2, 17))
    if leg2_17 != [(0, 11448, 480.812, 600.12, -25.32, 'pack', ''), (1, 11448, 483.991, 607.756, -25.321, 'pack', '')]:
        problems.append(f'leg 2 seq 17\'s units are {leg2_17}, not group 9\'s two Warlocks')

    def bare_unit(u):
        return (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3), u['role'],
                u['comment'])
    if sorted(map(bare_unit, units)) != sorted(map(bare_unit, was_units)):
        problems.append('the migration changes a unit row (group 9\'s two move with their pull row and no other row changes)')
    on = sorted((int(u['leg']), int(u['seq'])) for u in units)
    if on != sorted((2, 17) if k == (2, 16) else k for k in sorted((int(u['leg']), int(u['seq'])) for u in was_units)):
        problems.append('a unit row stands on another step than the plan without the file')

    # (2) each stand: on its pack's loop (leg 0) or 22-40 yd flat from every unit of its pack
    spawns, paths = P.read_spawns(429)
    loop = dmn_loop_points(paths[801894480])
    near_node = min(math.dist(DMN_MASTIFF_FLOOR_STAND[:2], n[:2]) for n in paths[801894480])
    if near_node > 30.0:
        problems.append(f'leg 0 seq 10 is {near_node:.1f} yd flat from the nearest node of the Mastiff loop 801894480 (over 30: '
                        'the patrol never comes into sight of the stand)')
    g16 = [math.dist(DMN_MASTIFF_FLOOR_STAND[:2], (float(u['x']), float(u['y'])))
           for u in pre_units if (int(u['leg']), int(u['seq'])) == (0, 17)]
    if len(g16) != 4 or min(g16) < DMN_STAND_MIN_YD:
        problems.append(f'leg 0 seq 10 is {min(g16, default=0):.1f} yd flat from pull group 16\'s Mage-Lords (under '
                        f'{DMN_STAND_MIN_YD:.0f}: the new stand wakes them with the patrol, the dmn-full2-2202 resume)')
    for stand, target in ((( 1, 21), (1, 22)), ((2, 2), (2, 3)), ((2, 16), (2, 17))):
        flat = [math.dist(dmn_xyz(rows[stand])[:2], (float(u['x']), float(u['y'])))
                for u in units if (int(u['leg']), int(u['seq'])) == target]
        if not flat:
            problems.append(f'leg {target[0]} seq {target[1]} has no unit row')
        elif min(flat) < DMN_STAND_MIN_YD or max(flat) > 40.0:
            problems.append(f'the stand at leg {stand[0]} seq {stand[1]} is {min(flat):.1f}-{max(flat):.1f} yd flat from the pack '
                            f'of leg {target[0]} seq {target[1]} (22-40 wanted: outside aggro, inside the shot)')
        elif math.dist(dmn_xyz(rows[stand]), dmn_xyz(rows[target])) > 60.0:
            problems.append(f'the stand at leg {stand[0]} seq {stand[1]} is over 60 yd from its pull row (the run reads one within 60)')

    # (3) the stands wake nothing that walks there: 22 yd (3D) from every creature on the stand's floor that no earlier pull owns
    owners = {}
    by_entry = {}
    for u in units:
        by_entry.setdefault(int(u['entry']), []).append(u)
    for sp in spawns:
        owners[sp['guid']] = {(int(u['leg']), int(u['seq'])) for u in by_entry.get(sp['entry'], ())
                              if math.dist((sp['x'], sp['y'], sp['z']), (float(u['x']), float(u['y']), float(u['z']))) < 0.05}
    for stand, st in DMN_STANDS.items():
        woke = []
        for sp in spawns:
            if abs(sp['z'] - st[2]) > 8.0 or any(k < stand for k in owners.get(sp['guid'], ())):
                continue
            d = math.dist(st, (sp['x'], sp['y'], sp['z']))
            if d < DMN_STAND_MIN_YD:
                woke.append(f'{sp["entry"]} {sp["guid"]} {d:.1f} yd')
        if woke:
            problems.append(f'the stand at leg {stand[0]} seq {stand[1]} is under {DMN_STAND_MIN_YD:.0f} yd (3D) from creatures no '
                            f'earlier pull owns: {sorted(woke)[:8]}')

    # (4) the header counts are the plan this file produces (the later Slip'kik and group 7 files drop pulls and unit rows)
    pre_slipkick_rows, pre_slipkick_units = final_plan('dire_maul_north', skip=('slipkik_moves', 'group7_detour', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    counts = header_counts(path, 'dire_maul_north')
    want = (len({k[0] for k in pre_slipkick_rows}), len(pre_slipkick_rows),
            sum(1 for r in pre_slipkick_rows.values() if r['kind'] == 'pull'), len(pre_slipkick_units))
    if counts != want:
        problems.append(f'the migration header counts {counts}, the plan it produces has {want} '
                        '(legs, steps, pulls, unit rows)')

    # (5) idempotent
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_STANDS_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_STANDS_FIX)
    if once != (pre_rows, pre_units):
        problems.append('applying the migration to the plan without it does not give the plan without the later file')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


DMN_LOOP_FLOOR_FIX = '2026_12_10_21_tortoisebots_plan_dire_maul_north_loop_floor.sql'
DMN_LOOP_G16_NEAR = (356.308, 27.844, -24.904)  # pull group 16's Mage-Lord: the nearest unit to that stand (26.3 yd, 3D)
DMN_LOOP_NEAR_YD = (22.0, 31.0)                 # the seq 11 pack's nearest unit: outside the aggro ring, inside a ranged shot
DMN_LOOP_FLOOR_CHANGED = {(0, 11), (0, 12), (0, 13), (0, 17)}


def test_dire_maul_north_loop_floor():
    """dmn-full3-0055: the stands of the Mastiff loop stay on its floor and pull group 16 goes before the loop.

    * leg 0 seq 12 (rest) and seq 13 (move) move from the old ledge stand 6 yd above the loop floor to the seq 10 point, so the
      loop's rests, stands and pulls sit on one floor and no walk back up is asked for (three stall:no-motion pauses);
    * the two pulls swap: seq 11 is pull group 16 (its row and its four 11441/11444 unit rows) and seq 17 the Mastiff patrol
      group 10 (its row and its four 13036 unit rows), so the party kills the pack that sits 12.4/12.6 yd from the loop point
      before it fights there; no step is added or dropped;
    * from the seq 10 stand the nearest unit of seq 11 is 22-31 yd (3D, 26.3 wanted) and none is under 22 yd, every rest/move row
      of leg 0 seq 10-16 is within 3 yd (3D) of that stand, the header counts are the plan this file produces (166 steps,
      71 pulls, 244 unit rows; later files drop two pulls and four unit rows) and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_LOOP_FLOOR_FIX)
    if not os.path.exists(path):
        return [f'{DMN_LOOP_FLOOR_FIX} is missing: the Mastiff loop\'s stands still sit 6 yd above its floor and pull group 16 is '
                'still pulled after the loop']
    text = open(path, encoding='utf-8').read()
    # a later file (patrols_first) rotates leg 0 seq 11, 14 and 17, the three rows this test pins: its row, unit and
    # idempotency assertions read the plan as this migration produced it, before that rotation
    rows, units = final_plan('dire_maul_north', skip=('patrols_first', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('loop_floor', 'patrols_first', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    # the plan this file produces: the later Slip'kik and group 7 files drop pulls and unit rows
    pre_slipkick_rows, pre_slipkick_units = final_plan('dire_maul_north', skip=('slipkik_moves', 'group7_detour', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    if (0, 10) not in rows:
        return ['leg 0 seq 10 is missing']
    stand = dmn_xyz(rows[(0, 10)])

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the rows: seq 12/13 on the seq 10 stand, seq 11/17 swapped, nothing else changes
    for seq, kind in ((12, 'rest'), (13, 'move')):
        row, was = rows.get((0, seq)), was_rows.get((0, seq))
        if row is None:
            problems.append(f'leg 0 seq {seq} is missing')
            continue
        if row['kind'] != kind:
            problems.append(f'leg 0 seq {seq} is {row["kind"]!r}, not {kind!r}')
        if dmn_xyz(row) != stand:
            problems.append(f'leg 0 seq {seq} {dmn_xyz(row)} is not the seq 10 stand {stand} (it sits a storey above the loop floor)')
        for col in row:
            if col not in ('x', 'y', 'z') and not close(row[col], was[col]):
                problems.append(f'leg 0 seq {seq} {col} is {row[col]!r}, the row it replaces has {was[col]!r}')
    for seq, source, comment in ((11, 17, 'pull group 16; stand pull from seq 10 (before the Mastiff loop, dmn-full3-0055)'),
                                 (17, 11, 'pull group 10 (Mastiff patrol); stand pull on its loop, after group 16')):
        row, was = rows.get((0, seq)), was_rows.get((0, source))
        if row is None or was is None:
            problems.append(f'leg 0 seq {seq} or seq {source} is missing')
            continue
        for col in ('kind', 'x', 'y', 'z', 'radius', 'entries', 'param', 'flags', 'item', 'timeout_s'):
            if not close(row[col], was[col]):
                problems.append(f'leg 0 seq {seq} {col} is {row[col]!r}, the seq {source} row it takes has {was[col]!r}')
        if row['comment'] != comment:
            problems.append(f'leg 0 seq {seq} comment is {row["comment"]!r}, not {comment!r}')
    if set(rows) != set(was_rows):
        problems.append('the migration adds or drops step rows')
    changed = {k for k in set(rows) & set(was_rows) if rows[k] != was_rows[k]}
    if changed != DMN_LOOP_FLOOR_CHANGED:
        problems.append(f'the migration changes the step rows {sorted(changed)}, not {sorted(DMN_LOOP_FLOOR_CHANGED)}')

    # the unit rows move with their pull row: the same rows under seq 11 and 17, in the same idx order
    def unit_tuple(u, seq):
        return (int(u['leg']), seq, int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                round(float(u['z']), 3), u['role'], u['comment'])
    swap = {(0, 11): 17, (0, 17): 11}
    got = sorted(unit_tuple(u, int(u['seq'])) for u in units)
    want = sorted(unit_tuple(u, swap.get((int(u['leg']), int(u['seq'])), int(u['seq']))) for u in was_units)
    if got != want:
        problems.append('the unit rows are not the plan without the file with seq 11 and 17\'s packs swapped')
    if len(pre_slipkick_units) != 244:
        problems.append(f'the plan has {len(pre_slipkick_units)} unit rows, not 244')
    g11 = sorted(int(u['entry']) for u in units if (int(u['leg']), int(u['seq'])) == (0, 11))
    g17 = sorted(int(u['entry']) for u in units if (int(u['leg']), int(u['seq'])) == (0, 17))
    if g11 != [11441, 11441, 11444, 11444]:
        problems.append(f'leg 0 seq 11\'s unit rows are {g11}, not pull group 16\'s 11441 x2 and 11444 x2')
    if g17 != [13036] * 4:
        problems.append(f'leg 0 seq 17\'s unit rows are {g17}, not the Mastiff patrol\'s 13036 x4')

    # (2) the seq 11 pack is a stand pull's shot from the seq 10 stand: 22-31 yd (3D), the Mage-Lord nearest
    near = [(math.dist(stand, (float(u['x']), float(u['y']), float(u['z']))), int(u['entry']),
             (float(u['x']), float(u['y']), float(u['z']))) for u in units if (int(u['leg']), int(u['seq'])) == (0, 11)]
    if not near:
        problems.append('leg 0 seq 11 has no unit row')
    else:
        d, entry, pt = min(near)
        if not DMN_LOOP_NEAR_YD[0] <= d <= DMN_LOOP_NEAR_YD[1]:
            problems.append(f'the nearest unit of leg 0 seq 11 is {d:.1f} yd (3D) from the seq 10 stand '
                            f'({DMN_LOOP_NEAR_YD[0]:.0f}-{DMN_LOOP_NEAR_YD[1]:.0f} wanted: outside aggro, inside a ranged shot)')
        elif entry != 11444 or math.dist(pt, DMN_LOOP_G16_NEAR) > 0.05:
            problems.append(f'the nearest unit of leg 0 seq 11 is {entry} at {pt}, not the Mage-Lord {DMN_LOOP_G16_NEAR}')

    # (3) one floor for the loop's rests and stands
    for seq in range(10, 17):
        row = rows.get((0, seq))
        if row is None or row['kind'] not in ('rest', 'move'):
            continue
        d = math.dist(dmn_xyz(row), stand)
        if d > 3.0:
            problems.append(f'leg 0 seq {seq} (a {row["kind"]} row) is {d:.1f} yd (3D) from the seq 10 stand: the loop\'s rests '
                            'and stands are not on one floor')

    # (4) the header counts are the plan this file produces
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in pre_slipkick_rows}), len(pre_slipkick_rows),
                   sum(1 for r in pre_slipkick_rows.values() if r['kind'] == 'pull'), len(pre_slipkick_units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the plan it produces has {want_counts} '
                        '(legs, steps, pulls, unit rows)')

    # (5) idempotent
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_LOOP_FLOOR_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_LOOP_FLOOR_FIX)
    if once != (rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


DMN_SLIPKIK_FIX = '2026_12_10_35_tortoisebots_plan_dire_maul_north_slipkik_moves.sql'
DMN_SLIPKIK_COMMENT = "Guard Slip'kik left alone: he cannot be attacked here (dmn-full4-0235)"
DMN_SLIPKIK_CHANGED = {(2, 10), (2, 20)}


def test_dire_maul_north_slipkik_moves():
    """dmn-full4-0235: Guard Slip'kik 14323 cannot be attacked on this core, so his pull and boss rows are plain moves.

    * leg 2 seq 10 (pull group 4, its one 14323 unit row) and seq 20 (boss 14323) become move rows on the point of the row
      before them (seq 9 and seq 19), so the plan walks through the leg 2 hall and never waits for a unit it cannot select
      (two 300 s "boss cannot be attacked" pauses at step 136 in the live run);
    * no step names 14323 and no unit row owns it; the other four bosses stay; every other step and unit row is the plan
      without the file and leg 2 is still 0..20;
    * the header counts are the plan this file produces (166 steps, 70 pulls, 243 unit rows; a later file drops one pull and
      three unit rows) and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_SLIPKIK_FIX)
    if not os.path.exists(path):
        return [f'{DMN_SLIPKIK_FIX} is missing: leg 2 still pulls and fights Guard Slip\'kik 14323, who cannot be attacked here']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('slipkik_moves', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the two rows are moves on the point before them, and they own nothing
    for seq, before, was_kind in ((10, 9, 'pull'), (20, 19, 'boss')):
        row, was = rows.get((2, seq)), was_rows.get((2, seq))
        if row is None or was is None or (2, before) not in rows or (2, before) not in was_rows:
            problems.append(f'leg 2 seq {seq} or seq {before} is missing')
            continue
        if was['kind'] != was_kind:
            problems.append(f'leg 2 seq {seq} was {was["kind"]!r}, not the {was_kind!r} row this fix removes')
        want = {'kind': 'move', 'entry': 0, 'entries': '', 'radius': 0, 'param': 0, 'flags': 0}
        for col, value in want.items():
            if not close(row[col], value):
                problems.append(f'leg 2 seq {seq} {col} is {row[col]!r}, not {value!r} (it is a plain move now)')
        if dmn_xyz(row) != dmn_xyz(rows[(2, before)]):
            problems.append(f'leg 2 seq {seq} {dmn_xyz(row)} is not the seq {before} point {dmn_xyz(rows[(2, before)])}')
        if row['comment'] != DMN_SLIPKIK_COMMENT:
            problems.append(f'leg 2 seq {seq} comment is {row["comment"]!r}, not {DMN_SLIPKIK_COMMENT!r}')

    # every other step and unit row is the plan without the file, minus the deleted 14323 unit row
    changed = {k for k in set(rows) | set(was_rows) if rows.get(k) != was_rows.get(k)}
    if changed != DMN_SLIPKIK_CHANGED:
        problems.append(f'the migration changes the step rows {sorted(changed)}, not {sorted(DMN_SLIPKIK_CHANGED)}')
    dropped = [u for u in was_units if (int(u['leg']), int(u['seq'])) == (2, 10)]
    if len(dropped) != 1 or int(dropped[0]['entry']) != 14323:
        problems.append(f'leg 2 seq 10\'s unit rows without the file are {dropped}, not one 14323 row')
    want_units = [u for u in was_units if (int(u['leg']), int(u['seq'])) != (2, 10)]
    if sorted(map(str, units)) != sorted(map(str, want_units)):
        problems.append('the unit rows are not the plan without the file with the seq 10 14323 row deleted')
    leg2 = sorted(k[1] for k in rows if k[0] == 2)
    if leg2 != list(range(len(leg2))):
        problems.append(f'leg 2 seqs are not 0..{len(leg2) - 1}: {leg2}')

    # (2) nothing in the plan names 14323 any more, and the four other bosses stay
    naming = [(k, r['kind']) for k, r in rows.items()
              if re.search(r'\b14323\b', f"{r.get('entry')} {r.get('entries')}")]
    if naming:
        problems.append(f'steps still name 14323: {sorted(naming)}')
    owning = [(int(u['leg']), int(u['seq'])) for u in units if str(u['entry']) == '14323']
    if owning:
        problems.append(f'unit rows still own 14323: {owning}')
    bosses = {int(r['entry']) for r in rows.values() if r['kind'] == 'boss'}
    if not {14326, 14321, 14325, 11501} <= bosses:
        problems.append(f'the boss steps are {sorted(bosses)}, not 14326, 14321, 14325, 11501 and 14323 removed')

    # (3) the header counts are the plan this file produces (the later group 7 file drops one pull and three unit rows), and
    # the fix adds and drops no step
    pre_group7_rows, pre_group7_units = final_plan('dire_maul_north', skip=('group7_detour', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in pre_group7_rows}), len(pre_group7_rows),
                   sum(1 for r in pre_group7_rows.values() if r['kind'] == 'pull'), len(pre_group7_units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the plan it produces has {want_counts} '
                        '(legs, steps, pulls, unit rows)')
    if want_counts != (5, 166, 70, 243):
        problems.append(f'the plan it produces is {want_counts}, not (5, 166, 70, 243)')
    if len(rows) != len(was_rows):
        problems.append(f'the migration adds or drops steps ({len(was_rows)} -> {len(rows)})')

    # the leg and boss rows stay: this file writes no plan, leg or boss row
    for table in ('ai_dungeon_plan', 'ai_dungeon_leg', 'ai_dungeon_boss'):
        if re.search(rf'\b(?:DELETE\s+FROM|UPDATE|INSERT\s+INTO)\s+`{table}`', text):
            problems.append(f'the migration writes {table} rows, not only the two steps')

    # (4) idempotent
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_SLIPKIK_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_SLIPKIK_FIX)
    if once != (rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


DMN_GROUP7_FIX = '2026_12_10_39_tortoisebots_plan_dire_maul_north_group7_detour.sql'
DMN_GROUP7_COMMENT = 'group 7 left alone: a dead-end side room, its walk back had no navmesh path (dmn-full5-0836)'
DMN_GROUP7_CHANGED = {(0, 41), (0, 42), (0, 43)}
DMN_GROUP7_GUIDS = (20134807, 20134823, 20134853)


def test_dire_maul_north_group7_detour():
    """dmn-full5-0836: group 7's dead-end side room is left alone, so its detour rows are moves on the corridor point.

    * leg 0 seq 41, 42 (pull group 7) and 43 become move rows on seq 40's point 306.667 72.533 -3.962 and own no unit row
      (after the fight dragged the lead to 276.9 82.0 the walk back to 297.067 82.667 had no navmesh path and the run paused
      twice, then stopped);
    * group 7's three spawns (spawns-map429.tsv 20134807, 20134823, 20134853) are owned by no unit row of the final plan, no
      row's point on their floor is within 30 yd flat of them and no walk segment passes within 20 yd flat: nothing needs the
      room;
    * every other step and unit row is the plan without the file, the header counts are the final plan's (166 steps, 69 pulls,
      240 unit rows) and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_GROUP7_FIX)
    if not os.path.exists(path):
        return [f'{DMN_GROUP7_FIX} is missing: the plan still walks west into group 7\'s dead-end room and back']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('group7_detour', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the three rows are moves on the corridor point and own nothing
    for seq, was_kind in ((41, 'move'), (42, 'pull'), (43, 'move')):
        row, was = rows.get((0, seq)), was_rows.get((0, seq))
        if row is None or was is None or (0, 40) not in rows:
            problems.append(f'leg 0 seq {seq} or seq 40 is missing')
            continue
        if was['kind'] != was_kind:
            problems.append(f'leg 0 seq {seq} was {was["kind"]!r}, not the {was_kind!r} row this fix replaces')
        want = {'kind': 'move', 'entry': 0, 'entries': '', 'radius': 0, 'param': 0, 'flags': 0}
        for col, value in want.items():
            if not close(row[col], value):
                problems.append(f'leg 0 seq {seq} {col} is {row[col]!r}, not {value!r} (it is a plain move now)')
        if dmn_xyz(row) != dmn_xyz(rows[(0, 40)]):
            problems.append(f'leg 0 seq {seq} {dmn_xyz(row)} is not the seq 40 point {dmn_xyz(rows[(0, 40)])}')
        if row['comment'] != DMN_GROUP7_COMMENT:
            problems.append(f'leg 0 seq {seq} comment is {row["comment"]!r}, not {DMN_GROUP7_COMMENT!r}')
        left = [u for u in units if (int(u['leg']), int(u['seq'])) == (0, seq)]
        if left:
            problems.append(f'leg 0 seq {seq} still has unit rows: {left[:3]}')

    # every other step and unit row is the plan without the file, minus seq 42's three group 7 rows
    changed = {k for k in set(rows) | set(was_rows) if rows.get(k) != was_rows.get(k)}
    if changed != DMN_GROUP7_CHANGED:
        problems.append(f'the migration changes the step rows {sorted(changed)}, not {sorted(DMN_GROUP7_CHANGED)}')
    dropped = sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3))
                     for u in was_units if (int(u['leg']), int(u['seq'])) == (0, 42))
    if dropped != [(11441, 253.919, 101.484), (11441, 262.402, 94.827), (11444, 253.062, 92.799)]:
        problems.append(f'leg 0 seq 42\'s unit rows without the file are {dropped}, not group 7\'s three Gordoks')
    want_units = [u for u in was_units if (int(u['leg']), int(u['seq'])) != (0, 42)]
    if sorted(map(str, units)) != sorted(map(str, want_units)):
        problems.append('the unit rows are not the plan without the file with seq 42\'s three rows deleted')

    # (2) group 7's room is a dead end: nothing owns its spawns or walks within reach of them
    spawns, _paths = P.read_spawns(429)
    group7 = [s for s in spawns if s['guid'] in DMN_GROUP7_GUIDS]
    if sorted((int(s['guid']), int(s['entry'])) for s in group7) != [(20134807, 11441), (20134823, 11441),
                                                                    (20134853, 11444)]:
        problems.append(f'spawns-map429.tsv has {group7}, not group 7\'s three Gordoks at 262.4 94.8 / 253.9 101.5 / '
                        '253.1 92.8')
    group7_pts = [(s['x'], s['y'], s['z']) for s in group7]
    owned = [(int(u['leg']), int(u['seq']), u['entry']) for u in units for s in group7
             if int(u['entry']) == int(s['entry'])
             and math.dist(dmn_xyz(u), (s['x'], s['y'], s['z'])) < 0.05]
    if owned:
        problems.append(f'unit rows still own group 7\'s spawns: {sorted(owned)}')
    near = [(k, round(d, 1)) for k, r in rows.items()
            if (d := dmn_flat_near(dmn_xyz(r), group7_pts)[0]) <= 30.0]
    if near:
        problems.append(f'rows come within 30 yd flat of group 7\'s room: {sorted(near)[:8]}')
    order = [rows[k] for k in sorted(rows)]
    cuts = []
    for a, b in zip(order, order[1:]):
        pa, pb = dmn_xyz(a), dmn_xyz(b)
        dx, dy = pb[0] - pa[0], pb[1] - pa[1]
        span = dx * dx + dy * dy
        for s in group7_pts:
            t = 0.0 if span == 0 else max(0.0, min(1.0, ((s[0] - pa[0]) * dx + (s[1] - pa[1]) * dy) / span))
            d = math.hypot(s[0] - (pa[0] + t * dx), s[1] - (pa[1] + t * dy))
            if d <= 20.0:
                cuts.append(((a['leg'], a['seq']), (b['leg'], b['seq']), round(d, 1)))
    if cuts:
        problems.append(f'walk segments pass within 20 yd flat of group 7: {cuts[:8]}')

    # (3) the header counts are the final plan's, and the fix adds and drops no step
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the final plan is {want_counts} (legs, steps, pulls, unit rows)')
    if want_counts != (5, 166, 69, 240):
        problems.append(f'the final plan is {want_counts}, not (5, 166, 69, 240)')
    if len(rows) != len(was_rows):
        problems.append(f'the migration adds or drops steps ({len(was_rows)} -> {len(rows)})')

    # (4) idempotent
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_GROUP7_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_GROUP7_FIX)
    if once != (rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


DMN_PATROLS_FIRST_FIX = '2026_12_10_51_tortoisebots_plan_dire_maul_north_patrols_first.sql'
DMN_PATROLS_FIRST_STAND = (337.0, 10.93, -19.4)
DMN_PATROLS_FIRST_ROTATION = ((11, 14), (14, 17), (17, 11))   # seq -> the seq whose row it takes
DMN_PATROLS_FIRST_STAND_MIN_YD = 25.0
DMN_PATROLS_FIRST_COMMENTS = {
    11: 'pull group 3 (Mastiff patrol); stand pull from seq 10, patrols first (dmn-fall-1942)',
    14: 'pull group 10 (Mastiff patrol); stand pull from seq 13, patrols first (dmn-fall-1942)',
    17: 'pull group 16; stand pull from seq 16, after both Mastiff patrols (dmn-fall-1942)',
}


def test_dire_maul_north_patrols_first():
    """dmn-fall-1942: both Mastiff patrols are pulled before pull group 16 from the floor stand 337.0 10.93 -19.4.

    * the live run dmn-fall-1942 (level 58) had Guard Mol'dar down with no pause but two wipes at step 11: the two Mastiff
      loops pass 15.0 and 15.5 yd from the stand and through pull group 16 itself, so one patrol walked into the stand and the
      other into the group 16 fight, and a group 16 Brute left alive after the wipe return stood 8.6 yd from the group 18
      stand;
    * leg 0 seq 11, 14 and 17 take the rows of seq 14, 17 and 11 field by field, only `seq` and `comment` change, and their
      unit rows move with them: the two 13036 patrols (seq 11 and 14) are shot from the same floor stand before the
      11441/11444 pack (seq 17);
    * every other step and unit row is the plan without the file, leg 0 stays 0..66 and no parking seq (911) is left;
    * the stand is 25 yd (3D) or more from every group 16 unit row, the header counts are the final plan's (166 steps,
      69 pulls, 240 unit rows) and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_PATROLS_FIRST_FIX)
    if not os.path.exists(path):
        return [f'{DMN_PATROLS_FIRST_FIX} is missing: both Mastiff patrols are still pulled after pull group 16']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('patrols_first', 'ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    def unit_cols(u):
        return tuple((col, str(u[col])) for col in sorted(u) if col != 'seq')

    # (1) the three rows take the row of the seq they rotate with: only seq and comment change
    for seq, source in DMN_PATROLS_FIRST_ROTATION:
        row, was = rows.get((0, seq)), was_rows.get((0, source))
        if row is None or was is None:
            problems.append(f'leg 0 seq {seq} or seq {source} is missing')
            continue
        for col in was:
            if col in ('seq', 'comment'):
                continue
            if not close(row.get(col), was.get(col)):
                problems.append(f'leg 0 seq {seq} {col} is {row.get(col)!r}, the seq {source} row it takes has {was.get(col)!r}')
        if row.get('comment') != DMN_PATROLS_FIRST_COMMENTS[seq]:
            problems.append(f'leg 0 seq {seq} comment is {row.get("comment")!r}, not {DMN_PATROLS_FIRST_COMMENTS[seq]!r}')
    changed = {k for k in set(rows) | set(was_rows) if rows.get(k) != was_rows.get(k)}
    if changed != {(0, seq) for seq, _source in DMN_PATROLS_FIRST_ROTATION}:
        problems.append(f'the migration changes the step rows {sorted(changed)}, not leg 0 seq 11, 14 and 17')
    for seq, source in DMN_PATROLS_FIRST_ROTATION:
        got = sorted(unit_cols(u) for u in units if (int(u['leg']), int(u['seq'])) == (0, seq))
        want = sorted(unit_cols(u) for u in was_units if (int(u['leg']), int(u['seq'])) == (0, source))
        if got != want:
            problems.append(f'leg 0 seq {seq}\'s unit rows are not the seq {source} rows with only seq changed')
    rotated = {(0, seq) for seq, _source in DMN_PATROLS_FIRST_ROTATION}
    if (sorted(unit_cols(u) for u in units if (int(u['leg']), int(u['seq'])) not in rotated) !=
            sorted(unit_cols(u) for u in was_units if (int(u['leg']), int(u['seq'])) not in rotated)):
        problems.append('a unit row outside leg 0 seq 11, 14 and 17 changed')
    leg0 = sorted(k[1] for k in rows if k[0] == 0)
    if leg0 != list(range(len(leg0))):
        problems.append(f'leg 0 seq is not 0..{len(leg0) - 1}')
    if (0, 911) in rows or any(int(u['seq']) == 911 for u in units):
        problems.append('the parking seq 911 is still in the plan')

    # (2) both Mastiff patrols come before pull group 16, each shot from the move row right before it
    if (rows[(0, 11)]['kind'] != 'pull' or str(rows[(0, 11)]['entries']) != '13036' or
            rows[(0, 14)]['kind'] != 'pull' or str(rows[(0, 14)]['entries']) != '13036'):
        problems.append(f'leg 0 seq 11 and 14 are not the two Mastiff (13036) patrol pulls')
    if rows[(0, 17)]['kind'] != 'pull' or str(rows[(0, 17)]['entries']) != '11441,11444':
        problems.append(f'leg 0 seq 17 is not pull group 16 (11441,11444)')
    for seq in (11, 14, 17):
        before = rows.get((0, seq - 1))
        if before is None or before['kind'] != 'move' or not all(
                close(a, b) for a, b in zip(dmn_xyz(before), DMN_PATROLS_FIRST_STAND)):
            problems.append(f'leg 0 seq {seq - 1} is not the move row at the floor stand {DMN_PATROLS_FIRST_STAND} before '
                            f'seq {seq}: {before and (before["kind"], dmn_xyz(before))}')

    # (3) the stand is outside pull group 16's aggro ring
    g16 = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (0, 17)]
    if not g16:
        problems.append('leg 0 seq 17 has no unit row')
    else:
        d = min(math.dist(DMN_PATROLS_FIRST_STAND, pt) for pt in g16)
        if d < DMN_PATROLS_FIRST_STAND_MIN_YD:
            problems.append(f'the floor stand is {d:.1f} yd (3D) from pull group 16 (under {DMN_PATROLS_FIRST_STAND_MIN_YD:.0f}: '
                            'the pack wakes with the patrol)')

    # (4) the header counts are the final plan's
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the final plan is {want_counts} (legs, steps, pulls, unit rows)')
    if want_counts != (5, 166, 69, 240):
        problems.append(f'the final plan is {want_counts}, not (5, 166, 69, 240)')

    # (5) idempotent
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_PATROLS_FIRST_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_PATROLS_FIRST_FIX)
    if once != (rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


DMN_RAMP_FOOT_FIX = '2026_12_11_30_tortoisebots_plan_dire_maul_north_ramp_foot_stand.sql'
DMN_RAMP_FOOT_STAND = (333.333, -3.2, -17.585)   # leg 0 seq 31, the foot of the south-west ramp
DMN_RAMP_FOOT_CHANGED = {(0, 10), (0, 12), (0, 13)}
DMN_RAMP_FOOT_LOOPS = (801890540, 801894480)


def test_dire_maul_north_ramp_foot_stand():
    """dmn-r7-0039: both Mastiff patrols are fought at the seq 31 ramp foot, 38 yd from pull group 16.

    * the live run dmn-r7-0039 (2026-12-11, level 58) lost all five at step 11: the first Mastiff patrol walked into the floor
      stand 337.0 10.93 -19.4 (15 yd from both loops) before the stand pull shot it, the fight spread east and a Brute and a
      Mage-Lord of pull group 16 (25.7 yd from that stand, inside a fleeing unit's 30 yd call for help) joined before the
      second patrol was shot on top;
    * leg 0 seq 10 (move) and seq 13 (move), the stands of the two patrol pulls, and seq 12 (rest) move to the seq 31 ramp foot
      333.333 -3.2 -17.585: only their x, y, z change and (seq 10 and 13) their comment, every unit row is unchanged, leg 0
      stays 0..66;
    * the stand is 15-31 yd flat from each Mastiff loop on the same floor, 35 yd (3D) or more from pull group 16 (the 30 yd
      flee call plus a margin) and 25 yd (3D) or more from the kennel Mastiffs of seq 49-51; seq 16 still stands at 337.0
      10.93 -19.4 before pull group 16;
    * the header counts are the final plan's (5 legs, 166 steps, 69 pulls, 240 unit rows) and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_RAMP_FOOT_FIX)
    if not os.path.exists(path):
        return [f'{DMN_RAMP_FOOT_FIX} is missing: the patrol stands still sit 25.7 yd from pull group 16 (a fleeing Mastiff '
                'calls it in)']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('ramp_foot_stand', 'courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the three rows: only the point changes, and the two stands' comment
    changed = {k for k in set(rows) | set(was_rows) if rows.get(k) != was_rows.get(k)}
    if changed != DMN_RAMP_FOOT_CHANGED:
        problems.append(f'the migration changes the step rows {sorted(changed)}, not {sorted(DMN_RAMP_FOOT_CHANGED)}')
    for seq in (10, 12, 13):
        row, was = rows.get((0, seq)), was_rows.get((0, seq))
        if row is None or was is None:
            problems.append(f'leg 0 seq {seq} is missing')
            continue
        allowed = {'x', 'y', 'z', 'comment'} if seq in (10, 13) else {'x', 'y', 'z'}
        for col in was:
            if col in allowed:
                continue
            if not close(row.get(col), was.get(col)):
                problems.append(f'leg 0 seq {seq} {col} is {row.get(col)!r}, the row it replaces has {was.get(col)!r}')

    def unit_tuple(u):
        return tuple((col, str(u[col])) for col in sorted(u))
    if sorted(map(unit_tuple, units)) != sorted(map(unit_tuple, was_units)):
        problems.append('a unit row changed')
    leg0 = sorted(k[1] for k in rows if k[0] == 0)
    if leg0 != list(range(67)):
        problems.append(f'leg 0 seq is {leg0[:3]}..{leg0[-3:]}, not 0..66')

    # (2) the three rows are on the seq 31 move point, and that point is on the mesh list
    for seq in (10, 12, 13):
        row = rows.get((0, seq))
        if row is not None and not all(close(row.get(col), v) for col, v in zip(('x', 'y', 'z'), DMN_RAMP_FOOT_STAND)):
            problems.append(f'leg 0 seq {seq} is at {(row.get("x"), row.get("y"), row.get("z"))}, not the ramp foot '
                            f'{DMN_RAMP_FOOT_STAND}')
    ramp = rows.get((0, 31))
    if ramp is None or ramp['kind'] != 'move' or not all(
            close(ramp.get(col), v) for col, v in zip(('x', 'y', 'z'), DMN_RAMP_FOOT_STAND)):
        problems.append(f'leg 0 seq 31 is not the move row at {DMN_RAMP_FOOT_STAND}: '
                        f'{ramp and (ramp["kind"], ramp.get("x"), ramp.get("y"), ramp.get("z"))}')
    probe = dmn_mesh_probe()
    if probe is None:
        problems.append('forever/data/dire-maul-north-mesh-points.tsv is missing')
    elif not any(e[0] == 'move' and all(close(a, b) for a, b in zip(e[1], DMN_RAMP_FOOT_STAND)) for e in probe):
        problems.append(f'{DMN_RAMP_FOOT_STAND} is not a move row of forever/data/dire-maul-north-mesh-points.tsv')

    # (3) the stands are the move rows right before the two patrol pulls; seq 16 still stands for pull group 16
    for stand_seq, pull_seq in ((10, 11), (13, 14)):
        stand, pull = rows.get((0, stand_seq)), rows.get((0, pull_seq))
        if stand is None or stand['kind'] != 'move':
            problems.append(f'leg 0 seq {stand_seq} is not the move row before the seq {pull_seq} pull')
        if pull is None or pull['kind'] != 'pull' or str(pull['entries']) != '13036' or not int(pull['flags']) & DMN_STAND_PULL:
            problems.append(f'leg 0 seq {pull_seq} is not a Mastiff (13036) stand pull')
    g16_stand, g16_pull = rows.get((0, 16)), rows.get((0, 17))
    if g16_stand is None or g16_stand['kind'] != 'move' or not all(
            close(g16_stand.get(col), v) for col, v in zip(('x', 'y', 'z'), DMN_MASTIFF_FLOOR_STAND)):
        problems.append(f'leg 0 seq 16 is not the move row at the floor stand {DMN_MASTIFF_FLOOR_STAND} before pull group 16')
    if g16_pull is None or g16_pull['kind'] != 'pull' or str(g16_pull['entries']) != '11441,11444':
        problems.append('leg 0 seq 17 is not pull group 16 (11441,11444)')

    # (4) the stand is outside the 30 yd call for help of pull group 16
    g16 = [(float(u['x']), float(u['y']), float(u['z'])) for u in units if (int(u['leg']), int(u['seq'])) == (0, 17)]
    if not g16:
        problems.append('leg 0 seq 17 has no unit row')
    elif min(math.dist(DMN_RAMP_FOOT_STAND, pt) for pt in g16) < 35.0:
        problems.append(f'the ramp foot is {min(math.dist(DMN_RAMP_FOOT_STAND, pt) for pt in g16):.1f} yd (3D) from pull '
                        'group 16 (under 35: a fleeing Mastiff calls it in)')

    # (5) a patrol that walks in meets the party on the stand: each loop 15-31 yd flat away, on the same floor
    _spawns, paths = P.read_spawns(429)

    def segment_yd(p, a, b):
        px, py, ax, ay, bx, by = p[0], p[1], a[0], a[1], b[0], b[1]
        dx, dy = bx - ax, by - ay
        if dx == 0 and dy == 0:
            return math.hypot(px - ax, py - ay)
        t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)))
        return math.hypot(px - (ax + t * dx), py - (ay + t * dy))

    for pid in DMN_RAMP_FOOT_LOOPS:
        loop = paths.get(pid)
        if not loop:
            problems.append(f'the patrol loop {pid} is missing from forever/data/plans/paths-map429.tsv')
            continue
        ring = loop + [loop[0]] if len(loop) > 2 else loop
        flat = min(segment_yd(DMN_RAMP_FOOT_STAND, a, b) for a, b in zip(ring, ring[1:]))
        if not 15.0 <= flat <= 31.0:
            problems.append(f'the ramp foot is {flat:.1f} yd flat from the patrol loop {pid} (want 15-31: the pack meets the '
                            'party on the stand, inside the tank\'s shot)')
        near = min(loop, key=lambda n: math.hypot(DMN_RAMP_FOOT_STAND[0] - n[0], DMN_RAMP_FOOT_STAND[1] - n[1]))
        if abs(DMN_RAMP_FOOT_STAND[2] - near[2]) > 10.0:
            problems.append(f'the ramp foot is {abs(DMN_RAMP_FOOT_STAND[2] - near[2]):.1f} yd (z) from loop {pid}\'s nearest '
                            f'node: another floor')

    # (6) the kennel Mastiffs of seq 49-51 stay out of the stand fight
    kennel = [(float(u['x']), float(u['y']), float(u['z'])) for u in units
              if int(u['leg']) == 0 and int(u['seq']) in (49, 50, 51)]
    if not kennel:
        problems.append('leg 0 seq 49-51 have no unit row')
    elif min(math.dist(DMN_RAMP_FOOT_STAND, pt) for pt in kennel) < 25.0:
        problems.append(f'the ramp foot is {min(math.dist(DMN_RAMP_FOOT_STAND, pt) for pt in kennel):.1f} yd (3D) from the '
                        'kennel Mastiffs of seq 49-51 (under 25)')

    # (7) the header counts are the final plan's
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the final plan is {want_counts} (legs, steps, pulls, unit rows)')
    if want_counts != (5, 166, 69, 240):
        problems.append(f'the final plan is {want_counts}, not (5, 166, 69, 240)')

    # (8) idempotent
    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_RAMP_FOOT_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_RAMP_FOOT_FIX)
    if once != (rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if twice != once:
        problems.append('the migration is not idempotent')
    return problems


def test_dire_maul_north_courtyard_stands():
    """dmn-r10: the dmn-full1-1349 live run stopped at step 101 with four wipes.

    * step 89 (leg 1 seq 22, pull group 8) was a fight with no pull event: the stand 413.26 310.47 sat 7.9, 12.4 and 14.3 yd from
      the patrol lanes 801348350, 801348210 and 802016150, and two of their Brutes joined the fight on the stand;
    * group 8's stand (leg 1 seq 21) moves to the probed north-edge point 420.0 322.0 15.238 (the courtyard floor below it ends at
      y 317.6; the mesh there is z 15.238), 25.6 yd (3D) from the pack's nearest unit and 20.1 / 23.9 / 25.9 yd flat from the
      three lanes;
    * a new move row at leg 1 seq 34 (385.0 168.0 2.9, 23.5 yd north of group 16's Mage-Lord) is the stand of group 16, whose
      pull becomes seq 35 (param 30, flag 8192) and every leg 1 step and unit row from the old seq 34 moves one seq up (Fengus
      48 -> 49);
    * the header counts are the final plan's (5 legs, 167 steps, 69 pulls, 240 unit rows), the two stands are in the mesh list
      within 1.5 yd, plan_clearance finds nothing on the new stand rows, and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_COURTYARD_FIX)
    if not os.path.exists(path):
        return [f'{DMN_COURTYARD_FIX} is missing: group 8 still stands 7.9 yd off a patrol lane and group 16 is a plain pull']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('courtyard_stands', 'patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the rows: seq 21 only moves, the new move at 34, every old leg 1 seq >= 34 one seq up, everything else unchanged
    row, was = rows.get((1, 21)), was_rows.get((1, 21))
    if row is None or was is None:
        problems.append('leg 1 seq 21 is missing')
    else:
        for col in was:
            if col in ('x', 'y', 'z', 'comment'):
                continue
            if row.get(col) != was.get(col):
                problems.append(f'leg 1 seq 21 {col} is {row.get(col)!r}, the row it replaces has {was.get(col)!r}')
        if not all(close(row.get(c), v) for c, v in zip(('x', 'y', 'z'), DMN_G8_NEW_STAND)):
            problems.append(f'leg 1 seq 21 is {(row.get("x"), row.get("y"), row.get("z"))}, not the new stand '
                            f'{DMN_G8_NEW_STAND}')
    new_move = rows.get((1, 34))
    if new_move is None or new_move['kind'] != 'move':
        problems.append(f'leg 1 seq 34 is {new_move and new_move["kind"]}, not the new move row of group 16\'s stand')
    old_max = max(s for (leg, s) in was_rows if leg == 1)
    for s in range(34, old_max + 1):
        new, old = rows.get((1, s + 1)), was_rows[(1, s)]
        if new is None:
            problems.append(f'leg 1 seq {s + 1} (the old seq {s}) is missing')
            continue
        for col in old:
            if col == 'seq':
                continue
            if s == 34 and col in ('param', 'flags', 'comment'):
                continue
            if new.get(col) != old.get(col):
                problems.append(f'leg 1 seq {s + 1} {col} is {new.get(col)!r}, the old seq {s} has {old.get(col)!r}')
        if s == 34:
            if int(new['param']) != 30 or int(new['flags']) != 8192:
                problems.append(f'leg 1 seq 35 is param {new["param"]}, flags {new["flags"]}, not the stand pull 30 / 8192')
            if str(new['comment']) == str(old['comment']):
                problems.append('leg 1 seq 35 keeps the old pull group 16 comment')
    was_by, new_by = {}, {}
    for u in was_units:
        was_by.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    for u in units:
        new_by.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    for s in range(34, old_max + 1):
        old_us = sorted(was_by.get((1, s), []), key=lambda u: int(u['idx']))
        new_us = sorted(new_by.get((1, s + 1), []), key=lambda u: int(u['idx']))
        if len(old_us) != len(new_us):
            problems.append(f'leg 1 seq {s + 1} has {len(new_us)} unit rows, the old seq {s} has {len(old_us)}')
            continue
        for o, n in zip(old_us, new_us):
            for col in o:
                if col == 'seq':
                    continue
                if n.get(col) != o.get(col):
                    problems.append(f'leg 1 seq {s + 1} idx {o["idx"]} {col} is {n.get(col)!r}, the old seq {s} has '
                                    f'{o.get(col)!r}')
    if (1, 34) in new_by:
        problems.append('the new move row 34 has unit rows')
    for k, old in was_rows.items():
        if k == (1, 21) or (k[0] == 1 and 34 <= k[1] <= old_max):
            continue
        if rows.get(k) != old:
            problems.append(f'leg {k[0]} seq {k[1]} changed, though it is outside the fix')
    if set(rows) != set(was_rows) | {(1, old_max + 1)}:
        problems.append(f'the plan\'s step rows are not the old {len(was_rows)} plus one new row')

    def unit_sig(u):
        return tuple((c, u[c]) for c in sorted(u) if c != 'seq')

    kept_old = sorted(unit_sig(u) for u in was_units if not (int(u['leg']) == 1 and int(u['seq']) >= 34))
    kept_new = sorted(unit_sig(u) for u in units if not (int(u['leg']) == 1 and int(u['seq']) >= 34))
    if kept_old != kept_new:
        problems.append('a unit row outside leg 1 seq >= 34 changed')
    leg1 = sorted(k[1] for k in rows if k[0] == 1)
    if leg1 != list(range(50)):
        problems.append(f'leg 1 seq is {leg1[:3]}..{leg1[-3:]}, not 0..49')
    if len(rows) != 167 or len(units) != 240:
        problems.append(f'the final plan is {len(rows)} steps and {len(units)} unit rows, not 167 / 240')

    # (2) both stands sit on the probed points and are in the mesh list within 1.5 yd
    probe = dmn_mesh_probe()
    if probe is None:
        problems.append('forever/data/dire-maul-north-mesh-points.tsv is missing')
    else:
        for k, want in (((1, 21), DMN_G8_NEW_STAND), ((1, 34), DMN_G16_STAND)):
            r = rows.get(k)
            if r is None:
                continue
            if not all(close(r.get(c), v) for c, v in zip(('x', 'y', 'z'), want)):
                problems.append(f'leg {k[0]} seq {k[1]} is not the probed point {want}')
            near = [e for e in probe if e[0] == r['kind'] and all(close(a, b) for a, b in zip(e[1], dmn_xyz(r)))]
            if not near:
                problems.append(f'leg {k[0]} seq {k[1]} {dmn_xyz(r)} is not in the mesh list')
            elif min(e[2] for e in near) > 1.5:
                problems.append(f'leg {k[0]} seq {k[1]} is {min(e[2] for e in near):.2f} yd off the mesh (over 1.5)')

    # (3) each stand is the move right before its stand pull
    for stand_seq, pull_seq, entries, what in ((21, 22, '11441,13036', 'pull group 8'),
                                               (34, 35, '11441,11444', 'pull group 16')):
        stand, pull = rows.get((1, stand_seq)), rows.get((1, pull_seq))
        if stand is None or stand['kind'] != 'move':
            problems.append(f'leg 1 seq {stand_seq} is not the move row before the seq {pull_seq} pull')
        if pull is None or pull['kind'] != 'pull' or str(pull['entries']) != entries \
                or int(pull['param']) != 30 or not int(pull['flags']) & DMN_STAND_PULL:
            problems.append(f'leg 1 seq {pull_seq} is not the {what} stand pull')

    # (4) group 8: the pack is 22-29 yd (3D) from the stand, and every patrol lane is 19.5 yd or more flat away
    def xyz(u):
        return (float(u['x']), float(u['y']), float(u['z']))

    def segment_yd(p, a, b):
        px, py, ax, ay, bx, by = p[0], p[1], a[0], a[1], b[0], b[1]
        dx, dy = bx - ax, by - ay
        if dx == 0 and dy == 0:
            return math.hypot(px - ax, py - ay)
        t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)))
        return math.hypot(px - (ax + t * dx), py - (ay + t * dy))

    stand8 = dmn_xyz(rows[(1, 21)]) if (1, 21) in rows else None
    pack8 = [xyz(u) for u in units if int(u['leg']) == 1 and int(u['seq']) == 22]
    if stand8 is None or not pack8:
        problems.append('group 8 has no stand or no unit row')
    else:
        near = min(math.dist(stand8, pt) for pt in pack8)
        if not 22.0 <= near <= 29.0:
            problems.append(f'group 8\'s stand is {near:.1f} yd (3D) from its nearest unit (want 22-29)')
    _spawns, paths = P.read_spawns(429)
    old_stand = (413.26, 310.47)
    for pid in (801348350, 801348210, 802016150):
        loop = paths.get(pid)
        if not loop:
            problems.append(f'the patrol loop {pid} is missing from forever/data/plans/paths-map429.tsv')
            continue
        ring = loop + [loop[0]] if len(loop) > 2 else loop
        flat = min(segment_yd(stand8[:2], a[:2], b[:2]) for a, b in zip(ring, ring[1:]))
        old_flat = min(segment_yd(old_stand, a[:2], b[:2]) for a, b in zip(ring, ring[1:]))
        if flat < 19.5:
            problems.append(f'the group 8 stand is {flat:.1f} yd flat from lane {pid} (want 19.5 or more)')
        if flat <= old_flat:
            problems.append(f'the group 8 stand is {flat:.1f} yd from lane {pid}, the old point {old_flat:.1f} (not farther)')

    # (5) group 16: its Mage-Lord is 22-29 yd from the new stand, and group 17 stays 50 yd or more away
    stand16 = dmn_xyz(rows[(1, 34)]) if (1, 34) in rows else None
    pack16 = [xyz(u) for u in units if int(u['leg']) == 1 and int(u['seq']) == 35]
    pack17 = [xyz(u) for u in units if int(u['leg']) == 1 and int(u['seq']) == 36]
    if stand16 is None or not pack16:
        problems.append('group 16 has no stand or no unit row')
    else:
        near = min(math.dist(stand16, pt) for pt in pack16)
        if not 22.0 <= near <= 29.0:
            problems.append(f'group 16\'s stand is {near:.1f} yd (3D) from its nearest unit (want 22-29)')
        if not pack17:
            problems.append('group 17 has no unit row')
        elif min(math.dist(stand16, pt) for pt in pack17) < 50.0:
            problems.append(f'group 16\'s stand is {min(math.dist(stand16, pt) for pt in pack17):.1f} yd (3D) from '
                            'group 17 (under 50)')

    # (6) plan_clearance has no finding on the new stand rows and no more errors than the plan without the fix
    findings = [f.text for f in PC.clearance_findings(rows, units, 429) if f.leg == 1 and f.seq in (34, 35)]
    if findings:
        problems.append(f'plan_clearance finds on the new stand rows: {findings[:3]}')
    errs, _warns = PC.clearance(rows, units, 429)
    was_errs, _was_warns = PC.clearance(was_rows, was_units, 429)
    if len(errs) > len(was_errs):
        problems.append(f'plan_clearance errors went from {len(was_errs)} to {len(errs)}')

    # (7) the header counts are the final plan's
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the final plan is {want_counts} (legs, steps, pulls, unit rows)')
    if want_counts != (5, 167, 69, 240):
        problems.append(f'the final plan is {want_counts}, not (5, 167, 69, 240)')

    # (8) idempotent
    def plan_sig(rs, us):
        return ({k: tuple(sorted(v.items())) for k, v in rs.items()},
                sorted(tuple((c, u[c]) for c in sorted(u)) for u in us))

    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_COURTYARD_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_COURTYARD_FIX)
    if plan_sig(*once) != plan_sig(rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if plan_sig(*twice) != plan_sig(*once):
        problems.append('the migration is not idempotent')
    return problems


def test_dire_maul_north_patrols_before_group8():
    """dmn-r11: the dmn-r10a-1817 live run (level 58) stopped at step 88, on group 8's ledge stand 420 322 15.238.

    * the party was attacked on arrival there, before any stand-pull order: the courtyard lane Brutes 20134835 (lane 801348350,
      20.1 yd flat from the stand) and 20134821 (lane 801348210, 23.9 yd) are inside a level-58 party's reach once it spreads, and
      no ledge point is 25 yd off both lanes (they run through the courtyard pack). Both Brutes are shot first from that same stand
      (leg 1 seq 22 and 24, after the move rows 21 and 23), so group 8 (seq 26) is pulled with both lanes dead and group 14
      (seq 34) keeps its two remaining units; the old group 11 row (seq 28) becomes the first of them.
    * on Captain Kromcrush's floor the stand 512.0 559.0 28.0 (25.2/28.8 yd from the two Reavers, 35.6 from the Warlock
      20134902, 38.0 from group 8) makes groups 6+7 one stand pull (seq 13, the Warlock 10.4 yd off the Reavers) and group 9 a
      stand pull from seq 17.
    * every changed stand keeps 25 yd to every pack unit and every patrol lane still alive at its row (its own lane is the
      documented patrols-first exception), the walk into the Kromcrush stand keeps 15 yd to every other pack, the plan is 170
      steps / 69 pulls / 240 unit rows, plan_clearance adds no error class on the rows this file leaves alone, and the migration
      is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_PATROLS_BEFORE_G8_FIX)
    if not os.path.exists(path):
        return [f'{DMN_PATROLS_BEFORE_G8_FIX} is missing: the courtyard lane Brutes still join group 8\'s stand pull']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    was_rows, was_units = final_plan('dire_maul_north', skip=('patrols_before_group8', 'kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    def units_by(us):
        out = {}
        for u in us:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        for k in out:
            out[k].sort(key=lambda u: int(u['idx']))
        return out

    def unit_sig(u, idx=True):
        return tuple((c, u[c]) for c in sorted(u) if c != 'seq' and (idx or c != 'idx'))

    def full_sig(u):
        return tuple((c, u[c]) for c in sorted(u))

    after_by, before_by = units_by(units), units_by(was_units)

    # (1) the rows as the tables have them: the two new stand pulls and their stands, group 8 and group 14, the shifted rows,
    # and every row this migration does not change (leg 1 seq <= 21, legs 0/2/4, leg 3 except 12, 13 and 18)
    for seq, kind, want, comment in ((22, 'pull', DMN_G11_PULL, 'pull group 11 first'),
                                     (23, 'move', DMN_G8_NEW_STAND, 'pull stand for the second patrol Brute'),
                                     (24, 'pull', DMN_G14_PULL, 'patrol Brute 20134821'),
                                     (25, 'move', DMN_G8_NEW_STAND, None)):
        r = rows.get((1, seq))
        if r is None:
            problems.append(f'leg 1 seq {seq} ({kind}) is missing')
            continue
        if r['kind'] != kind:
            problems.append(f'leg 1 seq {seq} is a {r["kind"]}, not a {kind}')
        if not all(close(r.get(c), v) for c, v in zip(('x', 'y', 'z'), want)):
            problems.append(f'leg 1 seq {seq} is {(r.get("x"), r.get("y"), r.get("z"))}, not {want}')
        if comment and comment not in str(r['comment']):
            problems.append(f'leg 1 seq {seq} comment is {r["comment"]!r}, not the {comment} row')
    for seq, radius, param, flags, entries in ((22, 5.0, 30, DMN_STAND_PULL, '11441'),
                                               (24, 5.0, 30, DMN_STAND_PULL, '11441')):
        r = rows.get((1, seq))
        if r is None:
            continue
        for col, want in (('radius', radius), ('param', param), ('flags', flags), ('timeout_s', 0), ('entries', entries)):
            if not close(r.get(col), want):
                problems.append(f'leg 1 seq {seq} {col} is {r.get(col)!r}, not {want!r}')
    for seq in (23, 25):
        r = rows.get((1, seq))
        if r is None:
            continue
        for col in ('radius', 'param', 'flags', 'timeout_s'):
            if not close(r.get(col), 0):
                problems.append(f'leg 1 seq {seq} {col} is {r.get(col)!r}, not 0')
        if str(r.get('entries')):
            problems.append(f'leg 1 seq {seq} entries are {r.get("entries")!r}, not empty')
    if (1, 25) in rows and (1, 21) in was_rows and not close(rows[(1, 25)]['comment'], was_rows[(1, 21)]['comment']):
        problems.append('leg 1 seq 25 does not keep the old seq 21 comment')
    if [unit_sig(u) for u in after_by.get((1, 22), [])] != [unit_sig(u) for u in before_by.get((1, 28), [])]:
        problems.append('leg 1 seq 22 does not carry the old seq 28 unit rows')
    if [unit_sig(u) for u in after_by.get((1, 24), [])] != [unit_sig(u) for u in before_by.get((1, 31), [])[:1]]:
        problems.append('leg 1 seq 24 is not the old seq 31 unit 0')
    if after_by.get((1, 23)) or after_by.get((1, 25)):
        problems.append('a new move row has unit rows')
    new, old = rows.get((1, 26)), was_rows.get((1, 22))
    if new is None or old is None:
        problems.append('leg 1 seq 26 (the old group 8 pull) is missing')
    else:
        for col in old:
            if col in ('seq', 'comment'):
                continue
            if not close(new.get(col), old.get(col)):
                problems.append(f'leg 1 seq 26 {col} is {new.get(col)!r}, the old seq 22 has {old.get(col)!r}')
        if [unit_sig(u) for u in after_by.get((1, 26), [])] != [unit_sig(u) for u in before_by.get((1, 22), [])]:
            problems.append('leg 1 seq 26 does not keep the old seq 22 unit rows')
    new, old = rows.get((1, 34)), was_rows.get((1, 31))
    if new is None or old is None:
        problems.append('leg 1 seq 34 (the old group 14 pull) is missing')
    else:
        for col in old:
            if col in ('seq', 'entries', 'comment'):
                continue
            if not close(new.get(col), old.get(col)):
                problems.append(f'leg 1 seq 34 {col} is {new.get(col)!r}, the old seq 31 has {old.get(col)!r}')
        if str(new.get('entries')) != '11444':
            problems.append(f'leg 1 seq 34 entries are {new.get("entries")!r}, not 11444 (its patrol Brute died)')
        if [unit_sig(u, idx=False) for u in after_by.get((1, 34), [])] != \
                [unit_sig(u, idx=False) for u in before_by.get((1, 31), [])[1:]]:
            problems.append('leg 1 seq 34 is not the old seq 31 without its unit 0')
    shift = {}
    for s in range(23, 28):
        shift[s] = 4
    for s in (29, 30):
        shift[s] = 3
    for s in range(32, 50):
        shift[s] = 3
    for old_seq, step in shift.items():
        new, old = rows.get((1, old_seq + step)), was_rows.get((1, old_seq))
        if new is None or old is None:
            problems.append(f'leg 1 seq {old_seq + step} (the old seq {old_seq}) is missing')
            continue
        for col in old:
            if col == 'seq':
                continue
            if not close(new.get(col), old.get(col)):
                problems.append(f'leg 1 seq {old_seq + step} {col} is {new.get(col)!r}, the old seq {old_seq} has '
                                f'{old.get(col)!r}')
        if [unit_sig(u) for u in after_by.get((1, old_seq + step), [])] != \
                [unit_sig(u) for u in before_by.get((1, old_seq), [])]:
            problems.append(f'leg 1 seq {old_seq + step} unit rows are not the old seq {old_seq}\'s')
    for k, old in was_rows.items():
        if k[0] in (0, 2, 4) or (k[0] == 1 and k[1] <= 21) or (k[0] == 3 and k[1] not in (12, 13, 18)):
            if rows.get(k) != old:
                problems.append(f'leg {k[0]} seq {k[1]} changed, though it is outside the fix')

    def unchanged_unit(k):
        return k[0] in (0, 2, 4) or (k[0] == 1 and k[1] <= 21) or (k[0] == 3 and k[1] not in (12, 13))
    kept_old = sorted(full_sig(u) for u in was_units if unchanged_unit((int(u['leg']), int(u['seq']))))
    kept_new = sorted(full_sig(u) for u in units if unchanged_unit((int(u['leg']), int(u['seq']))))
    if kept_old != kept_new:
        problems.append('a unit row outside the rows this migration rewrites changed')
    if sorted(k[1] for k in rows if k[0] == 1) != list(range(53)):
        problems.append('leg 1 seq is not 0..52')
    if len(rows) != 170 or len(units) != 240 or sum(1 for r in rows.values() if r['kind'] == 'pull') != 69:
        problems.append(f'the final plan is {len(rows)} steps / {sum(1 for r in rows.values() if r["kind"] == "pull")} pulls / '
                        f'{len(units)} unit rows, not 170 / 69 / 240')
    # leg 3: the stand, groups 6+7 as one pull, and group 9's stand pull
    r12, r13, r18 = rows.get((3, 12)), rows.get((3, 13)), rows.get((3, 18))
    if r12 is None or r12['kind'] != 'move' or not all(close(r12.get(c), v) for c, v in zip(('x', 'y', 'z'), DMN_KROM_6_7_STAND)):
        problems.append('leg 3 seq 12 is not the Kromcrush stand move')
    if r13 is None or r13['kind'] != 'pull':
        problems.append('leg 3 seq 13 is not a pull')
    else:
        for col, want in (('x', 485.35), ('y', 559.46), ('z', 27.91), ('radius', 11.5), ('param', 30),
                          ('flags', DMN_STAND_PULL), ('timeout_s', 0), ('entries', '11450,11448')):
            if not close(r13.get(col), want):
                problems.append(f'leg 3 seq 13 {col} is {r13.get(col)!r}, not {want!r}')
        want_units = [(0, 11450, 483.424, 555.2, 27.912), (1, 11450, 487.285, 563.714, 27.912),
                      (2, 11448, 476.998, 565.548, 27.998)]
        got = [(int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']))
               for u in after_by.get((3, 13), [])]
        if len(got) != len(want_units) or any(abs(g[0] - w[0]) or g[1] != w[1] or not all(close(a, b) for a, b in zip(g[2:], w[2:]))
                                              for g, w in zip(got, want_units)):
            problems.append(f'leg 3 seq 13 unit rows are {got}, not {want_units}')
    old18 = was_rows.get((3, 18))
    if r18 is None or old18 is None:
        problems.append('leg 3 seq 18 is missing')
    else:
        for col in old18:
            if col in ('seq', 'param', 'flags', 'comment'):
                continue
            if not close(r18.get(col), old18.get(col)):
                problems.append(f'leg 3 seq 18 {col} is {r18.get(col)!r}, the old row has {old18.get(col)!r}')
        if int(r18['param']) != 30 or not int(r18['flags']) & DMN_STAND_PULL:
            problems.append(f'leg 3 seq 18 is param {r18["param"]}, flags {r18["flags"]}, not the stand pull 30 / 8192')
        if [unit_sig(u) for u in after_by.get((3, 18), [])] != [unit_sig(u) for u in before_by.get((3, 18), [])]:
            problems.append('leg 3 seq 18 unit rows changed')

    # (2) liveness: with the helper's own owners_of, the two Brutes are pulled before group 8's row
    spawns, paths = P.read_spawns(429)
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)
    packs = [s for s in spawns if not s['path'] or s['path'] not in paths]

    def lane_end(pid):
        """plan_clearance's own lane death row: the latest row owning one of the lane's patrollers (None: no row owns one)."""
        end, first = None, True
        for sp in spawns:
            if sp['path'] != pid:
                continue
            o = owner.get(sp['guid'])
            if first:
                end, first = o, False
            elif end is not None:
                end = None if o is None else max(end, o)
        return end

    def alive(o, q):
        return o is None or o > q

    def lane_yd(p, pid):
        """The helper's own same-floor distance: plan_clearance measures a stand against a lane within 8 yd of height."""
        return min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[pid], closed=True))

    def segment_yd(p, a, b):
        """3D distance from p to the segment a-b."""
        ab = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
        ap = (p[0] - a[0], p[1] - a[1], p[2] - a[2])
        ln = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]
        t = 0.0 if ln == 0 else max(0.0, min(1.0, (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / ln))
        return math.dist(p, (a[0] + t * ab[0], a[1] + t * ab[1], a[2] + t * ab[2]))

    # (2a) both lane Brutes are owned before group 8, so their lanes are dead at its stand; the same stand keeps 25 yd to every
    # other living lane and pack, and group 8's own pack stays in shot (22-30 yd). The helper's roam matching also pairs
    # 20134821 with group 11's patrol row (lane 801348210 passes 8.8 yd off 358.645 306.02), so it may own it at seq 22: either
    # way it dies before seq 26.
    if owner.get(DMN_G11_BRUTE) != (1, 22):
        problems.append(f'the courtyard Brute {DMN_G11_BRUTE} is owned by {owner.get(DMN_G11_BRUTE)}, not (1, 22)')
    if owner.get(DMN_G14_BRUTE) is None or owner[DMN_G14_BRUTE] > (1, 24):
        problems.append(f'the courtyard Brute {DMN_G14_BRUTE} is owned by {owner.get(DMN_G14_BRUTE)}, not at or before (1, 24)')
    stand8 = dmn_xyz(rows.get((1, 25), rows[(1, 21)]))
    for pid in (DMN_G11_LANE, DMN_G14_LANE):
        end = lane_end(pid)
        if end is None or end >= (1, 26):
            problems.append(f'patrol lane {pid} is not dead at leg 1 seq 26 (its last owner is {end})')
    for pid in paths:
        if pid == DMN_G8_LANE or not alive(lane_end(pid), (1, 26)):
            continue
        d = lane_yd(stand8, pid)
        if d < 25.0:
            problems.append(f'leg 1 seq 25 stands {d:.1f} yd (same floor) from patrol lane {pid}, still alive at seq 26')
    own8 = set(per_row.get((1, 26), []))
    for s in packs:
        if s['guid'] in own8 or not alive(owner.get(s['guid']), (1, 26)):
            continue
        d = math.dist(stand8, (s['x'], s['y'], s['z']))
        if d < 25.0:
            problems.append(f'leg 1 seq 25 stands {d:.1f} yd from the living {s["entry"]} {s["guid"]} it does not pull')
    nearest8 = min((math.dist(stand8, (float(u['x']), float(u['y']), float(u['z']))) for u in after_by.get((1, 26), [])),
                   default=None)
    if nearest8 is None:
        problems.append('group 8 has no unit row')
    elif not 22.0 <= nearest8 <= 30.0:
        problems.append(f'group 8\'s nearest unit is {nearest8:.1f} yd from the seq 25 stand (want 22-30, in shot)')

    # (2b) each new stand pull's stand stays 25 yd from group 8's pack (living until seq 26) and its own lane is inside 30 yd
    for stand_seq, pull_seq, lane in ((21, 22, DMN_G11_LANE), (23, 24, DMN_G14_LANE)):
        st = dmn_xyz(rows[(1, stand_seq)])
        for s in packs:
            if s['guid'] in own8 or not alive(owner.get(s['guid']), (1, pull_seq)):
                continue
            d = math.dist(st, (s['x'], s['y'], s['z']))
            if d < 25.0:
                problems.append(f'leg 1 seq {stand_seq} stands {d:.1f} yd from the living {s["entry"]} {s["guid"]}')
        d = lane_yd(st, lane)
        if d > 30.0:
            problems.append(f'leg 1 seq {pull_seq} pulls lane {lane}, {d:.1f} yd from its stand (out of the ranged shot)')

    # (2c) Kromcrush's floor: the stand clears every other pack and lane, the Warlock belongs to the stand pull with no living
    # joiner, and group 9's stand is clear of everything it does not pull
    stand12 = dmn_xyz(rows[(3, 12)])
    own13 = set(per_row.get((3, 13), []))
    own13_pts = [(float(u['x']), float(u['y']), float(u['z'])) for u in after_by.get((3, 13), [])]
    if not own13_pts:
        problems.append('leg 3 seq 13 has no unit row')
    else:
        near = min(math.dist(stand12, p) for p in own13_pts)
        if not 25.0 <= near <= 30.0:
            problems.append(f'leg 3 seq 12 stands {near:.1f} yd from its pull\'s nearest unit (want 25-30)')
        for s in packs:
            if s['guid'] in own13 or not alive(owner.get(s['guid']), (3, 13)):
                continue
            d = math.dist(stand12, (s['x'], s['y'], s['z']))
            if d < 25.0:
                problems.append(f'leg 3 seq 12 stands {d:.1f} yd from the living {s["entry"]} {s["guid"]}')
        for pid in paths:
            if not alive(lane_end(pid), (3, 13)):
                continue
            d = lane_yd(stand12, pid)
            if d < 25.0:
                problems.append(f'leg 3 seq 12 stands {d:.1f} yd from living lane {pid}')
        if owner.get(20134902) != (3, 13):
            problems.append(f'the Warlock 20134902 is owned by {owner.get(20134902)}, not (3, 13)')
        for s in packs:
            if s['guid'] in own13 or not alive(owner.get(s['guid']), (3, 13)):
                continue
            d = min(math.dist((s['x'], s['y'], s['z']), p) for p in own13_pts)
            if d < 16.5:
                problems.append(f'the living {s["entry"]} {s["guid"]} is {d:.1f} yd from leg 3 seq 13\'s units and joins')
    stand17 = dmn_xyz(rows[(3, 17)])
    own18 = set(per_row.get((3, 18), []))
    own18_pts = [(float(u['x']), float(u['y']), float(u['z'])) for u in after_by.get((3, 18), [])]
    if not own18_pts:
        problems.append('leg 3 seq 18 has no unit row')
    else:
        for s in spawns:
            if s['guid'] in own18 or not alive(owner.get(s['guid']), (3, 18)):
                continue
            d = math.dist(stand17, (s['x'], s['y'], s['z']))
            if d < 25.0:
                problems.append(f'leg 3 seq 17 stands {d:.1f} yd from the living {s["entry"]} {s["guid"]}')
        near18 = min(math.dist(stand17, p) for p in own18_pts)
        if not 22.0 <= near18 <= 31.0:
            problems.append(f'leg 3 seq 18\'s nearest unit is {near18:.1f} yd from its stand (want 22-31, in shot)')

    # (2d) walks on the real route: the ledge rows share one point, and each Kromcrush walk keeps 15 yd to every other pack
    for seq in (21, 23, 25):
        r = rows.get((1, seq))
        if r is None or not all(close(r.get(c), v) for c, v in zip(('x', 'y', 'z'), DMN_G8_NEW_STAND)):
            problems.append(f'leg 1 seq {seq} is not the ledge stand {DMN_G8_NEW_STAND}')

    def walk_problems(pa, pb, own_key, label):
        own = set(per_row.get(own_key, []))
        out = []
        for s in packs:
            if s['guid'] in own or not alive(owner.get(s['guid']), own_key):
                continue
            d = segment_yd((s['x'], s['y'], s['z']), pa, pb)
            if d < 15.0:
                out.append(f'{label} passes {d:.1f} yd from the living {s["entry"]} {s["guid"]}')
        return out

    problems += walk_problems(dmn_xyz(rows[(3, 11)]), dmn_xyz(rows[(3, 12)]), (3, 13), 'the walk from leg 3 seq 11 to 12')
    problems += walk_problems(dmn_xyz(rows[(3, 12)]), dmn_xyz(rows[(3, 14)]), (3, 14), 'the walk from leg 3 seq 12 to 14')

    # (3) plan_clearance over the changed rows: nothing on the new Kromcrush rows, no stand finding on the new ledge rows, and
    # on the rows this file shifts untouched no new class, except King Gordok's spawn path (a boss's static path, already flagged
    # before this fix). The helper's stand-fallback walk and lane joiner rule report on the reshaped ledge rows themselves.
    scope = PC.scope_rows((1, 20, 34), (3, 10, 19))
    after_f = PC.clearance_findings(rows, units, 429, scope=scope)
    before_f = PC.clearance_findings(was_rows, was_units, 429, scope=scope)
    after_e = [f for f in after_f if f.level == 'error']
    before_e = [f for f in before_f if f.level == 'error']
    print(f'   plan_clearance legs 1:20-34, 3:10-19: {len(after_e)} errors / {len(after_f) - len(after_e)} warnings after, '
          f'{len(before_e)} errors / {len(before_f) - len(before_e)} warnings before')
    for f in after_e:
        if f.leg == 3 and f.seq in (12, 13, 18):
            problems.append(f'plan_clearance reports on the new Kromcrush rows: {f.text}')
        if f.leg == 1 and f.seq in (25, 26) and f.what == 'stand':
            problems.append(f'plan_clearance reports the ledge stand of leg 1 seq {f.seq}: {f.text}')
    shifted = {23: 27, 24: 28, 25: 29, 26: 30, 27: 31, 29: 32, 30: 33}
    known = {(shifted[f.seq], f.what, f.kind, f.ident) for f in before_e if f.leg == 1 and f.seq in shifted}
    for f in after_e:
        if f.leg == 1 and f.seq in set(shifted.values()) and f.ident != DMN_KING_LANE \
                and (f.seq, f.what, f.kind, f.ident) not in known:
            problems.append(f'plan_clearance finds a new class on the shifted leg 1 seq {f.seq}: {f.text}')

    # (4) the header counts are this file's plan and the migration is idempotent
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the final plan is {want_counts} (legs, steps, pulls, unit rows)')
    if want_counts != (5, 170, 69, 240):
        problems.append(f'the final plan is {want_counts}, not (5, 170, 69, 240)')

    def plan_sig(rs, us):
        return ({k: tuple(sorted(v.items())) for k, v in rs.items()},
                sorted(tuple((c, u[c]) for c in sorted(u)) for u in us))

    once = apply_migration(was_rows, was_units, text, 'dire_maul_north', source=DMN_PATROLS_BEFORE_G8_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_PATROLS_BEFORE_G8_FIX)
    if plan_sig(*once) != plan_sig(rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if plan_sig(*twice) != plan_sig(*once):
        problems.append('the migration is not idempotent')

    # (5) the three new move points are on the probed mesh list within 1.5 yd
    probe = dmn_mesh_probe()
    if probe is None:
        problems.append('forever/data/dire-maul-north-mesh-points.tsv is missing')
    else:
        for k in ((1, 23), (1, 25), (3, 12)):
            r = rows.get(k)
            if r is None:
                continue
            near = [e for e in probe if e[0] == r['kind'] and all(close(a, b) for a, b in zip(e[1], dmn_xyz(r)))]
            if not near:
                problems.append(f'leg {k[0]} seq {k[1]} {dmn_xyz(r)} is not in the mesh list')
            elif min(e[2] for e in near) > 1.5:
                problems.append(f'leg {k[0]} seq {k[1]} is {min(e[2] for e in near):.2f} yd off the mesh (over 1.5)')
    return problems


def test_dire_maul_north_kromcrush_rests():
    """dmn-r12: the dmn-r11b-0323 live run (level 58) stood 18 s off the end of pull group 5 when it sent the stand pull of
    groups 6+7 (leg 3 seq 13), and group 9 had no rest before it either: every death on Captain Kromcrush's floor was to a Gordok
    Reaver 11450 of those two three-elite pulls.

    * a full rest before each: leg 3 seq 12 on the seq 10 walk point 540.533 541.333 29.638 (46.2 yd from the nearest living
      unit, group 8's Reaver 20302371) and seq 18 on the old seq 16 walk point 500.0 485.867 29.638 (59.9 yd from 20302376, the
      Warlock's lane 68.5 yd), so the walk into each rest is a move the plan already had;
    * the two stand pulls and their stands stay stand pulls, each move row immediately before its pull and the rest before that;
      the walks into and out of a rest keep 25 yd to every living unit and lane (25.1 and 27.1 yd at the stand ends);
    * two steps added, so leg 3 is renumbered from seq 12 and every later row keeps its values; the plan is 172 steps / 69 pulls
      / 240 unit rows, plan_clearance adds no error on the new or moved rows, and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_KROMCRUSH_RESTS_FIX)
    if not os.path.exists(path):
        return [f'{DMN_KROMCRUSH_RESTS_FIX} is missing: both three-elite pulls on Kromcrush\'s floor start with no rest']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))
    before_rows, before_units = final_plan('dire_maul_north', skip=('kromcrush_rests', 'ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    def units_by(us):
        out = {}
        for u in us:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        for k in out:
            out[k].sort(key=lambda u: int(u['idx']))
        return out

    def unit_sig(u):
        return tuple((c, u[c]) for c in sorted(u) if c != 'seq')

    after_by, before_by = units_by(units), units_by(before_units)

    # (1) the rows as the migration's table has them, comment and all
    want_rows = {
        12: ('rest', 0, DMN_KROM_6_7_REST, 0, 0, DMN_REST_FULL, '',
             'rest to the full lines before pull groups 6+7 (three elites), on the seq 10 walk point, 46.2 yd from the nearest '
             'living unit (dmn-r11b-0323: pulled 18 s after group 5 at 65 %)'),
        13: ('move', 0, DMN_KROM_6_7_STAND, 0, 0, 0, '',
             'pull stand for groups 6+7: 25.2/28.8 yd from the Reavers 20302374/20302373, 35.6 yd from the Warlock 20134902, '
             '38.0 yd from group 8 (dmn-r10a-1817)'),
        14: ('pull', 0, (485.35, 559.46, 27.91), 11.5, 30, DMN_STAND_PULL, '11450,11448',
             'pull groups 6+7 (two Reavers and the Warlock 10.4 yd off them: one fight); stand pull from seq 13 (dmn-r10a-1817)'),
        15: ('pull', 0, (491.5, 524.79, 27.92), 7.4, 0, 0, '11450', 'pull group 8'),
        16: ('move', 0, (495.467, 487.2, 30.438), 0, 0, 0, '', 'approach path'),
        17: ('move', 0, DMN_KROM_G9_REST, 0, 0, 0, '', 'approach path'),
        18: ('rest', 0, DMN_KROM_G9_REST, 0, 0, DMN_REST_FULL, '',
             'rest to the full lines before pull group 9 (three elites), on the seq 17 walk point, 59.9 yd from the nearest '
             'living unit (dmn-r11b-0323)'),
        19: ('move', 0, DMN_KROM_G9_STAND, 0, 0, 0, '', 'pull group 9 stand'),
        20: ('pull', 0, (563.23, 480.03, 29.49), 10.21, 30, DMN_STAND_PULL, '11448,11450',
             'pull group 9; stand pull from seq 19 (533.36 482.79: 27.1/30.3 yd from its Reavers, 35.0 from the Warlock; '
             'dmn-r10a-1817)'),
        21: ('boss', 14325, (627.59, 481.721, 29.463), 0, 0, 0, '', 'boss'),
    }
    want_units = {
        14: [(11450, 483.424, 555.2, 27.912, 'pack'), (11450, 487.285, 563.714, 27.912, 'pack'),
             (11448, 476.998, 565.548, 27.998, 'pack')],
        15: [(11450, 497.733, 523.807, 27.998, 'pack'), (11450, 484.101, 523.808, 27.998, 'pack')],
        20: [(11448, 568.204, 479.525, 29.547, 'pack'), (11450, 563.17, 488.312, 29.463, 'pack'),
             (11450, 558.31, 472.244, 29.464, 'pack')],
        21: [(14325, 627.59, 481.721, 29.463, 'boss')],
    }
    for seq, (kind, entry, point, radius, param, flags, entries, comment) in sorted(want_rows.items()):
        r = rows.get((3, seq))
        if r is None:
            problems.append(f'leg 3 seq {seq} is missing')
            continue
        if r['kind'] != kind:
            problems.append(f'leg 3 seq {seq} is a {r["kind"]}, not a {kind}')
        if int(r['entry']) != entry:
            problems.append(f'leg 3 seq {seq} entry is {r["entry"]}, not {entry}')
        for col, want in (('x', point[0]), ('y', point[1]), ('z', point[2]), ('radius', radius), ('item', 0),
                          ('param', param), ('flags', flags), ('timeout_s', 0), ('door', 0)):
            if not close(r.get(col), want):
                problems.append(f'leg 3 seq {seq} {col} is {r.get(col)!r}, not {want!r}')
        if str(r.get('entries')) != entries:
            problems.append(f'leg 3 seq {seq} entries are {r.get("entries")!r}, not {entries!r}')
        if str(r.get('comment')) != comment:
            problems.append(f'leg 3 seq {seq} comment is {r.get("comment")!r}, not {comment!r}')
    for seq, want in sorted(want_units.items()):
        got = [(int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'])
               for u in after_by.get((3, seq), [])]
        if len(got) != len(want) or any(g[0] != w[0] or g[4] != w[4] or not all(close(a, b) for a, b in zip(g[1:4], w[1:4]))
                                        for g, w in zip(got, want)):
            problems.append(f'leg 3 seq {seq} unit rows are {got}, not {want}')
    for seq in (12, 18):
        if after_by.get((3, seq)):
            problems.append(f'leg 3 seq {seq} is a rest row with unit rows')

    # (2) the shifted rows: the old 12-16 are the new 13-17, the old 17-19 the new 19-21, and only the three comments that name
    # their row (two stand pulls, the walk row that is now group 9's stand) differ
    shift = {s: s + 1 for s in range(12, 17)}
    shift.update({s: s + 2 for s in range(17, 20)})
    for old_seq, new_seq in sorted(shift.items()):
        new, old = rows.get((3, new_seq)), before_rows.get((3, old_seq))
        if new is None or old is None:
            problems.append(f'leg 3 seq {new_seq} (the old seq {old_seq}) is missing')
            continue
        for col in old:
            if col == 'seq' or (col == 'comment' and new_seq in (14, 19, 20)):
                continue
            if not close(new.get(col), old.get(col)):
                problems.append(f'leg 3 seq {new_seq} {col} is {new.get(col)!r}, the old seq {old_seq} has {old.get(col)!r}')
        if [unit_sig(u) for u in after_by.get((3, new_seq), [])] != [unit_sig(u) for u in before_by.get((3, old_seq), [])]:
            problems.append(f'leg 3 seq {new_seq} unit rows are not the old seq {old_seq}\'s')
    for k, old in before_rows.items():
        if k[0] == 3 and k[1] >= 12:
            continue
        if rows.get(k) != old:
            problems.append(f'leg {k[0]} seq {k[1]} changed, though it is outside the rows this migration rewrites')

    def outside_fix(k):
        return not (k[0] == 3 and k[1] >= 12)

    kept_old = sorted(unit_sig(u) for u in before_units if outside_fix((int(u['leg']), int(u['seq']))))
    kept_new = sorted(unit_sig(u) for u in units if outside_fix((int(u['leg']), int(u['seq']))))
    if kept_old != kept_new:
        problems.append('a unit row outside leg 3 seq >= 12 changed')
    if sorted(k[1] for k in rows if k[0] == 3) != list(range(22)):
        problems.append('leg 3 seq is not 0..21')
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    if len(rows) != 172 or pulls != 69 or len(units) != 240:
        problems.append(f'the final plan is {len(rows)} steps / {pulls} pulls / {len(units)} unit rows, not 172 / 69 / 240')
    counts = header_counts(path, 'dire_maul_north')
    want_counts = (len({k[0] for k in rows}), len(rows), pulls, len(units))
    if counts != want_counts:
        problems.append(f'the migration header counts {counts}, the final plan is {want_counts} (legs, steps, pulls, unit rows)')
    if want_counts != (5, 172, 69, 240):
        problems.append(f'the final plan is {want_counts}, not (5, 172, 69, 240)')

    # (3) liveness at each rest row, with the helper's own owners_of: every pack unit and patrol lane still alive there is
    # DMN_KROM_REST_MIN_YD (flat, one floor) or more away, and the walks into and out of the rest keep DMN_KROM_WALK_MIN_YD (3D)
    spawns, paths = P.read_spawns(429)
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)
    packs = [s for s in spawns if not s['path'] or s['path'] not in paths]

    def lane_end(pid):
        """plan_clearance's own lane death row: the latest row owning one of the lane's patrollers (None: no row owns one)."""
        end, first = None, True
        for sp in spawns:
            if sp['path'] != pid:
                continue
            o = owner.get(sp['guid'])
            if first:
                end, first = o, False
            elif end is not None:
                end = None if o is None else max(end, o)
        return end

    def alive(o, q):
        return o is None or o > q

    def lane_yd(p, pid):
        """The helper's own same-floor distance: plan_clearance measures against a lane within 8 yd of height."""
        return min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[pid], closed=True))

    def segment_yd(p, a, b):
        """3D distance from p to the segment a-b."""
        ab = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
        ap = (p[0] - a[0], p[1] - a[1], p[2] - a[2])
        ln = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]
        t = 0.0 if ln == 0 else max(0.0, min(1.0, (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / ln))
        return math.dist(p, (a[0] + t * ab[0], a[1] + t * ab[1], a[2] + t * ab[2]))

    for q in ((3, 12), (3, 18)):
        p = dmn_xyz(rows[q])
        near = min(((math.hypot(p[0] - s['x'], p[1] - s['y']), s['guid']) for s in packs
                    if alive(owner.get(s['guid']), q) and abs(p[2] - s['z']) <= 8.0), default=(float('inf'), None))
        lane = min(((lane_yd(p, pid), pid) for pid in paths if alive(lane_end(pid), q)), default=(float('inf'), None))
        print(f'   leg 3 seq {q[1]} rest: nearest living unit {near[0]:.1f} yd ({near[1]}), nearest living lane '
              f'{lane[0]:.1f} yd ({lane[1]})')
        if near[0] < DMN_KROM_REST_MIN_YD:
            problems.append(f'leg 3 seq {q[1]} rests {near[0]:.1f} yd from the living unit {near[1]} (under '
                            f'{DMN_KROM_REST_MIN_YD:.0f})')
        if lane[0] < DMN_KROM_REST_MIN_YD:
            problems.append(f'leg 3 seq {q[1]} rests {lane[0]:.1f} yd from the living lane {lane[1]} (under '
                            f'{DMN_KROM_REST_MIN_YD:.0f})')
        prev = rows.get((3, q[1] - 1))
        nxt = next((rows[(3, s)] for s in range(q[1] + 1, 22) if rows[(3, s)]['kind'] == 'move'), None)
        if prev is None or nxt is None:
            problems.append(f'leg 3 seq {q[1]} has no row before it or no move row after it')
            continue
        for pa, pb, label in ((dmn_xyz(prev), p, f'the walk from leg 3 seq {q[1] - 1} to {q[1]}'),
                              (p, dmn_xyz(nxt), f'the walk from leg 3 seq {q[1]} to the stand')):
            for s in packs:
                if not alive(owner.get(s['guid']), q):
                    continue
                d = segment_yd((s['x'], s['y'], s['z']), pa, pb)
                if d < DMN_KROM_WALK_MIN_YD:
                    problems.append(f'{label} passes {d:.1f} yd from the living {s["entry"]} {s["guid"]} (under '
                                    f'{DMN_KROM_WALK_MIN_YD:.0f})')
            for pid in paths:
                if not alive(lane_end(pid), q):
                    continue
                ring = paths[pid]
                ring = ring + [ring[0]] if len(ring) > 2 else ring
                d = min(segment_yd((a[0], a[1], a[2]), pa, pb) for a, b in zip(ring, ring[1:]))
                if d < DMN_KROM_WALK_MIN_YD:
                    problems.append(f'{label} passes {d:.1f} yd from the living lane {pid} (under '
                                    f'{DMN_KROM_WALK_MIN_YD:.0f})')

    # each stand pull keeps its stand as the move right before it, and a full rest before that
    for pull_seq, stand_seq in ((14, 13), (20, 19)):
        stand, rest, pull = rows.get((3, stand_seq)), rows.get((3, stand_seq - 1)), rows.get((3, pull_seq))
        if stand is None or stand['kind'] != 'move':
            problems.append(f'leg 3 seq {stand_seq} is not the move row of the seq {pull_seq} stand pull')
        if rest is None or rest['kind'] != 'rest' or not int(rest['flags']) & DMN_REST_FULL:
            problems.append(f'leg 3 seq {stand_seq - 1} is not the full rest before the seq {pull_seq} stand pull')
        if pull is None or pull['kind'] != 'pull' or not int(pull['flags']) & DMN_STAND_PULL:
            problems.append(f'leg 3 seq {pull_seq} is not a stand pull')
        elif stand is not None and dmn_xyz(pull) == dmn_xyz(stand):
            problems.append(f'leg 3 seq {pull_seq} pulls from its own stand point')
    for seq in (14, 20):
        stand, pull = rows.get((3, seq - 1)), rows[(3, seq)]
        own = [dmn_xyz(u) for u in after_by.get((3, seq), [])]
        if not own:
            problems.append(f'leg 3 seq {seq} has no unit row')
            continue
        near = min(math.dist(dmn_xyz(stand), p) for p in own)
        if not DMN_STAND_MIN_YD <= near <= DMN_STAND_MAX_YD:
            problems.append(f'leg 3 seq {seq - 1} stands {near:.1f} yd from its pull (want {DMN_STAND_MIN_YD:.0f}-'
                            f'{DMN_STAND_MAX_YD:.0f}, outside aggro and inside the shot)')

    # (4) plan_clearance over leg 3 seq 10-21: nothing on the new or moved rows, and the same error set on the rows this file
    # does not move (compared after the seq shift)
    scope = PC.scope_rows((3, 10, 21))
    after_f = PC.clearance_findings(rows, units, 429, scope=scope)
    before_f = PC.clearance_findings(before_rows, before_units, 429, scope=scope)
    after_e = [f for f in after_f if f.level == 'error']
    before_e = [f for f in before_f if f.level == 'error']
    print(f'   plan_clearance leg 3:10-21: {len(after_e)} errors / {len(after_f) - len(after_e)} warnings after, '
          f'{len(before_e)} errors / {len(before_f) - len(before_e)} warnings before')
    for f in after_e:
        if f.leg == 3 and f.seq >= 12:
            problems.append(f'plan_clearance reports on the new or moved leg 3 seq {f.seq}: {f.text}')
    kept_before = {(f.seq, f.what, f.kind, f.ident) for f in before_e if f.seq < 12}
    kept_after = {(f.seq, f.what, f.kind, f.ident) for f in after_e if f.seq < 12}
    if kept_before != kept_after:
        problems.append(f'plan_clearance errors on the rows this migration does not move changed: {sorted(kept_before)} -> '
                        f'{sorted(kept_after)}')

    # (5) the migration applied twice is the final plan, and its text fits the tables' columns
    def plan_sig(rs, us):
        return ({k: tuple(sorted(v.items())) for k, v in rs.items()},
                sorted(tuple((c, u[c]) for c in sorted(u)) for u in us))

    once = apply_migration(before_rows, before_units, text, 'dire_maul_north', source=DMN_KROMCRUSH_RESTS_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_KROMCRUSH_RESTS_FIX)
    if plan_sig(*once) != plan_sig(rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if plan_sig(*twice) != plan_sig(*once):
        problems.append('the migration is not idempotent')
    table = P.parse_sql(text)
    for (t, c), w in WIDTH.items():
        for r in table.get(t, (None, []))[1]:
            if c in r and isinstance(r[c], str) and len(r[c]) > w:
                problems.append(f'{t}.{c} is {len(r[c])} characters (column {w}): {r[c][:40]}...')
    return problems


def test_dire_maul_north_ramp_patrols_first():
    """dmn-r13: the live runs dmn-r10a-1817 and dmn-r11a-0324 (level 58) both died at global step 88 (leg 1 seq 21), the walk
    from the ramp top to group 8's ledge stand, before any stand pull was sent: the north ramp is on Guard Fengus's lane and beside
    the ramp Mage-Lord's, and four ledge-edge Brutes run the ledge's north edge 10.7-19.2 yd from the ramp top.

    * three stands and six stand pulls before that walk: S1 414.0 336.5 2.97 on the lower corridor for Guard Fengus (14321) and
      then the ramp Mage-Lord (11444, its group-5 patrol row never held a row), the ramp points S2a 393.25 330.0 5.57 and S2b
      393.3 324.0 8.17 for the four ledge-edge Brutes (spawns 20134835, 20134821, 20201615, 20201617), each pulled from its stand
      with the no-walk flag, one fight at a time;
    * every walk and stand of leg 1 seq 16-35 keeps DMN_RAMP_CLEAR_YD (2D, one floor) from every living pack unit and patrol lane,
      except walk 16's start (group 7's fight point lies on Guard Fengus's lane: 4.4 yd) and the Mage-Lord's lane there (19.4 yd on
      the walk, 27.5 yd at S1), and each stand pull's own lane (4.4 / 27.5 / 25.1 / 25.8 / 27.7 / 27.1 yd);
    * the plan is 181 steps / 73 pulls / 235 unit rows, plan_clearance adds no error on the whole plan (185 -> 175), and the planes
      the helper still reports on the six patroller rows are its documented patrols-first exception;
    * the three stands are in the mesh list within 1.0 yd, and the migration is idempotent."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_RAMP_PATROLS_FIRST_FIX)
    if not os.path.exists(path):
        return [f'{DMN_RAMP_PATROLS_FIRST_FIX} is missing: the walk to group 8\'s ledge stand crosses the ramp patrols']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip=('ramp_rests', 'ramp_stands_sight'))
    before_rows, before_units = final_plan('dire_maul_north', skip=('ramp_patrols_first', 'ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    def units_by(us):
        out = {}
        for u in us:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        for k in out:
            out[k].sort(key=lambda u: int(u['idx']))
        return out

    def unit_sig(u):
        return tuple((c, u[c]) for c in sorted(u) if c != 'seq')

    after_by, before_by = units_by(units), units_by(before_units)

    # (1) the rows as the migration's table has them, comment and all
    want_rows = {
        16: ('move', 0, DMN_RAMP_S1, 0, 0, 0, '',
             'stand for Guard Fengus and the ramp Mage-Lord: 27.5 yd from the Mage-Lord lane 802016980 (dmn-r11a-0324)'),
        17: ('pull', 0, (414.038, 340.912, 2.852), 5, 30, DMN_RAMP_PATROL_FLAGS, '14321',
             'Guard Fengus first: his lane 800843790 runs over the ramp and this corridor; stand pull from seq 16, waits for his '
             'lap (dmn-r11a-0324)'),
        18: ('move', 0, DMN_RAMP_S1, 0, 0, 0, '', 'stand for the ramp Mage-Lord 20201698'),
        19: ('pull', 0, (386.508, 335.908, 4.06), 5, 30, DMN_RAMP_PATROL_FLAGS, '11444',
             'the ramp Mage-Lord 20201698 (lane 802016980, 6.5 yd from the ramp walk; its group-5 patrol row never held): stand '
             'pull from seq 18 (dmn-r11a-0324)'),
        20: ('rest', 0, DMN_RAMP_S1, 0, 0, DMN_REST_FULL, '', 'rest to the full lines before the ramp Brutes'),
        21: ('move', 0, (393.6, 336.533, 2.971), 0, 0, 0, '', 'approach path'),
        22: ('move', 0, (393.067, 336.0, 2.971), 0, 0, 0, '', 'approach path'),
        23: ('move', 0, DMN_RAMP_S2A, 0, 0, 0, '',
             'ramp stand for the Brute 20134835: 25.1 yd from its lane 801348350, 32+ yd from the other edge lanes'),
        24: ('pull', 0, (390.459, 305.043, 11.212), 5, 30, DMN_RAMP_PATROL_FLAGS, '11441',
             'ledge-edge Brute 20134835 (lane 801348350, 10.7 yd from the ramp top); stand pull from seq 23 (dmn-r11a-0324)'),
        25: ('move', 0, DMN_RAMP_S2B, 0, 0, 0, '',
             'ramp stand for the three other ledge-edge Brutes: 25.8/27.7/27.1 yd from lanes 801348210/802016150/802016170'),
        26: ('pull', 0, (393.205, 298.152, 11.209), 5, 30, DMN_RAMP_PATROL_FLAGS, '11441',
             'ledge-edge Brute 20134821 (lane 801348210, 17.3 yd from the ramp top); stand pull from seq 25 (dmn-r11a-0324)'),
        27: ('move', 0, DMN_RAMP_S2B, 0, 0, 0, '', 'ramp stand for the Brute 20201615'),
        28: ('pull', 0, (393.103, 296.272, 11.203), 5, 30, DMN_RAMP_PATROL_FLAGS, '11441',
             'ledge-edge Brute 20201615 (lane 802016150, 19.2 yd from the ramp top; was in group 12); stand pull from seq 27 '
             '(dmn-r11a-0324)'),
        29: ('move', 0, DMN_RAMP_S2B, 0, 0, 0, '', 'ramp stand for the Brute 20201617'),
        30: ('pull', 0, (393.602, 296.909, 11.203), 5, 30, DMN_RAMP_PATROL_FLAGS, '11441',
             "ledge-edge Brute 20201617 (lane 802016170, 18.6 yd from the ramp top; group 8's patrol), shot on the north edge "
             '29+ yd from its pack; stand pull from seq 29 (dmn-r11a-0324)'),
        31: ('rest', 0, DMN_RAMP_S2B, 0, 0, DMN_REST_FULL, '',
             'rest to the full lines before group 8 (four ledge-edge Brutes dead)'),
        32: ('move', 0, (393.333, 320.0, 9.905), 0, 0, 0, '', 'approach path'),
        33: ('move', 0, (393.6, 315.467, 11.238), 0, 0, 0, '', 'approach path'),
        34: ('move', 0, (420.0, 322.0, 15.238), 0, 0, 0, '',
             'pull group 8 stand: 25.2 yd from its pack, every courtyard lane dead (dmn-r11a-0324)'),
        35: ('pull', 0, (442.33, 303.07, 11.2), 16.38, 30, DMN_STAND_PULL, '11441,13036',
             'pull group 8; stand pull from seq 34 (all four ledge-edge Brutes dead)'),
    }
    for seq, (kind, entry, point, radius, param, flags, entries, comment) in sorted(want_rows.items()):
        r = rows.get((1, seq))
        if r is None:
            problems.append(f'leg 1 seq {seq} is missing')
            continue
        if r['kind'] != kind:
            problems.append(f'leg 1 seq {seq} is a {r["kind"]}, not a {kind}')
        if int(r['entry']) != entry:
            problems.append(f'leg 1 seq {seq} entry is {r["entry"]}, not {entry}')
        for col, want in (('x', point[0]), ('y', point[1]), ('z', point[2]), ('radius', radius), ('item', 0),
                          ('param', param), ('flags', flags), ('timeout_s', 0), ('door', 0)):
            if not close(r.get(col), want):
                problems.append(f'leg 1 seq {seq} {col} is {r.get(col)!r}, not {want!r}')
        if str(r.get('entries')) != entries:
            problems.append(f'leg 1 seq {seq} entries are {r.get("entries")!r}, not {entries!r}')
        if str(r.get('comment')) != comment:
            problems.append(f'leg 1 seq {seq} comment is {r.get("comment")!r}, not {comment!r}')

    want_units = {
        13: [(13036, 479.575, 340.598, 2.852, 'pack'), (13036, 475.894, 342.681, 2.852, 'pack')],
        17: [(14321, 385.594, 316.105, 11.221, 'pack')],
        19: [(11444, 386.408, 340.569, 2.865, 'pack')],
        24: [(11441, 350.716, 306.468, 11.207, 'pack')],
        26: [(11441, 420.708, 212.934, 11.215, 'pack')],
        28: [(11441, 332.414, 296.704, 11.204, 'pack')],
        30: [(11441, 436.962, 297.392, 11.203, 'pack')],
    }
    for seq, want in sorted(want_units.items()):
        got = [(int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role']) for u in after_by.get((1, seq), [])]
        if len(got) != len(want) or any(g[0] != w[0] or g[4] != w[4] or not all(close(a, b) for a, b in zip(g[1:4], w[1:4]))
                                        for g, w in zip(got, want)):
            problems.append(f'leg 1 seq {seq} unit rows are {got}, not {want}')
    for seq in (14, 15):
        if [unit_sig(u) for u in after_by.get((1, seq), [])] != [unit_sig(u) for u in before_by.get((1, seq), [])]:
            problems.append(f'leg 1 seq {seq} unit rows changed')

    def same_units(seq, src, count=None):
        got = [(int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment'])
               for u in after_by.get((1, seq), [])]
        want = [(int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment'])
                for u in before_by.get(src, [])][:count]
        return got == want

    if len(before_by.get((1, 26), [])) != 9:
        problems.append('the plan without this migration does not hold 9 unit rows on leg 1 seq 26')
    elif not same_units(35, (1, 26), 6) or len(after_by.get((1, 35), [])) != 6:
        problems.append('leg 1 seq 35 is not the old seq 26\'s first six unit rows (the patrol Brute and its duplicates are gone)')
    if len(before_by.get((1, 32), [])) != 5:
        problems.append('the plan without this migration does not hold 5 unit rows on leg 1 seq 32')
    elif not same_units(41, (1, 32), 2) or len(after_by.get((1, 41), [])) != 2:
        problems.append('leg 1 seq 41 is not the old seq 32\'s first two unit rows (the Brute 20201615 died at seq 28)')
    for seq in range(36, 62):
        if seq in (41, 61):
            continue
        if not same_units(seq, (1, seq - 9)):
            problems.append(f'leg 1 seq {seq} unit rows are not the old seq {seq - 9}\'s')
    if after_by.get((1, 61)):
        problems.append('leg 1 seq 61 (the boss row) still has a unit row')

    # every copied row keeps its values, only the seq moves (the table's own rows are above)
    for seq in range(36, 62):
        new, old = rows.get((1, seq)), before_rows.get((1, seq - 9))
        if new is None or old is None:
            problems.append(f'leg 1 seq {seq} (the old seq {seq - 9}) is missing')
            continue
        for col in old:
            if col == 'seq':
                continue
            if not close(new.get(col), old.get(col)):
                problems.append(f'leg 1 seq {seq} {col} is {new.get(col)!r}, the old seq {seq - 9} has {old.get(col)!r}')
    for k, old in before_rows.items():
        if k[0] == 1 and k[1] >= 16:
            continue
        if rows.get(k) != old:
            problems.append(f'leg {k[0]} seq {k[1]} changed, though it is outside the rows this migration rewrites')
    for seq in range(16):
        if rows.get((1, seq)) != before_rows.get((1, seq)):
            problems.append(f'leg 1 seq {seq} step row changed')

    def outside_fix(u):
        return not (int(u['leg']) == 1 and int(u['seq']) >= 13)

    kept_old = sorted(unit_sig(u) for u in before_units if outside_fix(u))
    kept_new = sorted(unit_sig(u) for u in units if outside_fix(u))
    if kept_old != kept_new:
        problems.append('a unit row outside leg 1 seq >= 13 changed')
    if sorted(k[1] for k in rows if k[0] == 1) != list(range(62)):
        problems.append('leg 1 seq is not 0..61')
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    if len(rows) != 181 or pulls != 73 or len(units) != 235:
        problems.append(f'the final plan is {len(rows)} steps / {pulls} pulls / {len(units)} unit rows, not 181 / 73 / 235')
    counts = header_counts(path, 'dire_maul_north')
    if counts != (5, 181, 73, 235):
        problems.append(f'the migration header counts {counts}, the final plan is (5, 181, 73, 235)')
    if set(re.findall(r"`leg` = (\d+)", text)) != {'1'}:
        problems.append('the migration names legs other than 1')
    if set(re.findall(r"WHERE `plan` = '(\w+)'", text)) - {'dire_maul_north'}:
        problems.append('the migration names another plan')
    probe = dmn_mesh_probe()
    if probe is None:
        problems.append('forever/data/dire-maul-north-mesh-points.tsv is missing')
    else:
        for pt in (DMN_RAMP_S1, DMN_RAMP_S2A, DMN_RAMP_S2B):
            hit = [e for e in probe if e[0] == 'move' and all(abs(a - b) <= 0.0015 for a, b in zip(e[1], pt))]
            if not hit:
                problems.append(f'the stand {pt} is not in the mesh list')
            elif min(e[2] for e in hit) > 1.0:
                problems.append(f'the stand {pt} is {min(e[2] for e in hit):.2f} yd off the mesh (over 1.0)')

    # (2) liveness and distance, with the helper's own owner map and geometry: the party's spot is the row for a move or rest, the
    # stand for a stand pull and the pull point for a plain pull; every living pack unit and patrol lane stays DMN_RAMP_CLEAR_YD
    # (2D, one floor) off it, but the documented own lanes of the patrols-first stands and the Mage-Lord lane on walk 16
    spawns, paths = P.read_spawns(429)
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)
    by_guid = {s['guid']: s for s in spawns}
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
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
    packs = [s for s in spawns if not s['path'] or s['path'] not in paths]

    def alive(o, q):
        return o is None or o > q

    def point_unit_yd(p, s):
        return PC._seg_point_z((s['x'], s['y'], s['z']), p, p, 8.0)

    def seg_unit_yd(a, b, s):
        pt = (s['x'], s['y'], s['z'])
        return PC._seg_seg(a, b, pt, pt, 8.0)

    def point_lane_yd(p, pid):
        return min(PC._seg_point_z(p, a, b, 8.0) for a, b in lane_segs[pid])

    def seg_lane_yd(a, b, pid):
        return min(PC._seg_seg(a, b, c, d, 8.0) for c, d in lane_segs[pid])

    def stand_own(seq):
        """The stand pull `seq`'s move row stands for: the pull right after it, when what follows is a stand pull."""
        nxt = rows.get((1, seq + 1))
        if (rows[(1, seq)]['kind'] == 'move' and nxt is not None and nxt['kind'] in ('pull', 'boss')
                and int(nxt['flags']) & DMN_STAND_PULL and int(nxt['flags']) & 16777216):
            return (1, seq + 1)
        return None

    def own_of(key):
        own = tuple(per_row.get(key, ()))
        return own, tuple(sorted({by_guid[g]['path'] for g in own if g in by_guid and by_guid[g]['path']}))

    checks = []   # (row seq, 'walk'|'stand'|'rest', a, b or None)
    pos = dmn_xyz(rows[(1, 15)])
    for seq in range(16, 36):
        r = rows[(1, seq)]
        here = dmn_xyz(r)
        if r['kind'] in ('move', 'rest'):
            if math.dist(pos, here) > 0.5:
                checks.append((seq, 'walk', pos, here))
            if r['kind'] == 'move' and stand_own(seq) is not None:
                checks.append((seq, 'stand', here, None))
            elif r['kind'] == 'rest':
                checks.append((seq, 'rest', here, None))
            pos = here
        elif r['kind'] in ('pull', 'boss'):
            if int(r['flags']) & DMN_STAND_PULL and rows[(1, seq - 1)]['kind'] == 'move':
                checks.append((seq, 'stand', dmn_xyz(rows[(1, seq - 1)]), None))
                pos = dmn_xyz(rows[(1, seq - 1)])
            else:
                if math.dist(pos, here) > 0.5:
                    checks.append((seq, 'walk', pos, here))
                pos = here

    floors = {(16, 'walk', 'lane', DMN_RAMP_MAGELORD_LANE): 19.0,   # the Mage-Lord lane crosses the lower corridor walk
              (16, 'stand', 'lane', DMN_RAMP_MAGELORD_LANE): 27.0}  # but stays outside it at S1
    seen = {}
    for seq, what, a, b in checks:
        if what == 'stand':
            own_key = (1, seq) if rows[(1, seq)]['kind'] in ('pull', 'boss') else stand_own(seq)
        else:
            own_key = stand_own(seq) if what == 'walk' else None   # a walk into a stand pull: that pull's own lane
        own_units, own_lanes = own_of(own_key)
        q = (1, seq)
        unit_vals = sorted(((point_unit_yd(a, s) if b is None else seg_unit_yd(a, b, s)), s['guid'], s['entry'])
                           for s in packs if alive(owner.get(s['guid']), q))
        lane_vals = sorted(((point_lane_yd(a, pid) if b is None else seg_lane_yd(a, b, pid)), pid)
                           for pid in lane_segs if alive(lane_end.get(pid), q))
        near_u = next((x for x in unit_vals if x[1] not in own_units), (float('inf'), None, None))
        near_l = next((x for x in lane_vals if x[1] not in own_lanes), (float('inf'), None))
        seen[(seq, what)] = {'units': {g: d for d, g, _e in unit_vals}, 'lanes': {pid: d for d, pid in lane_vals},
                             'own_units': own_units, 'own_lanes': own_lanes, 'near_u': near_u, 'near_l': near_l}
        hit = seen[(seq, what)]
        own_text = ''
        if own_lanes:
            own_text = ', own lanes ' + ', '.join(f'{pid} {hit["lanes"][pid]:.1f}' for pid in own_lanes if pid in hit['lanes'])
        print(f'   leg 1 seq {seq} {what}: nearest living unit {near_u[0]:.1f} yd ({near_u[1]}), nearest living lane '
              f'{near_l[0]:.1f} yd ({near_l[1]}){own_text}')
        for d, guid, entry in unit_vals:
            if guid in own_units:
                continue
            if d < DMN_RAMP_CLEAR_YD:
                problems.append(f'leg 1 seq {seq} {what} passes {d:.1f} yd from the living {entry} {guid} (under '
                                f'{DMN_RAMP_CLEAR_YD:.0f})')
        for d, pid in lane_vals:
            if pid in own_lanes:
                continue
            floor = floors.get((seq, what, 'lane', pid), DMN_RAMP_CLEAR_YD)
            if d < floor:
                problems.append(f'leg 1 seq {seq} {what} passes {d:.1f} yd from the living lane {pid} (under {floor:.0f})')

    def expect(label, got, want, tol=0.15):
        if got is None or abs(got - want) > tol:
            problems.append(f'{label} is {got if got is None else round(got, 2)} yd, the probe measured {want}')

    w16 = seen.get((16, 'walk'), {'lanes': {}, 'units': {}})
    expect('walk 16 to Guard Fengus\'s lane 800843790', w16['lanes'].get(DMN_RAMP_FENGUS_LANE), 4.4)
    expect('walk 16 to the Mage-Lord lane 802016980', w16['lanes'].get(DMN_RAMP_MAGELORD_LANE), 19.4)
    expect('S1 (seq 16) to the Mage-Lord lane 802016980', seen.get((16, 'stand'), {'lanes': {}})['lanes'].get(
        DMN_RAMP_MAGELORD_LANE), 27.5)
    s1_mage = seen.get((18, 'stand'), {'near_u': (float('inf'),), 'near_l': (float('inf'),)})
    if min(s1_mage['near_u'][0], s1_mage['near_l'][0]) < 30.0:
        problems.append('the S1 stand for the ramp Mage-Lord is under 30 yd from another living unit or lane')
    s2a = seen.get((23, 'stand'), {'lanes': {}, 'near_l': (float('inf'),)})
    expect('S2a to the Brute 20134835 lane 801348350', s2a['lanes'].get(801348350), 25.1)
    if s2a['near_l'][0] < 30.0:
        problems.append(f'S2a stands {s2a["near_l"][0]:.1f} yd from another living lane (under 30)')
    s2b = seen.get((25, 'stand'), {'lanes': {}})
    expect('S2b to the Brute 20134821 lane 801348210', s2b['lanes'].get(801348210), 25.8)
    expect('S2b to the Brute 20201615 lane 802016150', s2b['lanes'].get(802016150), 27.7)
    expect('S2b to the Brute 20201617 lane 802016170', s2b['lanes'].get(802016170), 27.1)
    s2b2 = seen.get((26, 'stand'), {'near_l': (float('inf'), None)})
    expect('S2b (seq 26) to the nearest other living lane 802016170', s2b2['near_l'][0], 27.1)
    if s2b2['near_l'][1] != 802016170:
        problems.append(f'S2b (seq 26) nearest other living lane is {s2b2["near_l"][1]}, not 802016170')
    expect('walk 34 to the Mastiff 20198307', seen.get((34, 'walk'), {'units': {}})['units'].get(20198307), 25.3)
    want_owners = {20084379: (1, 17), 20201698: (1, 19), 20134835: (1, 24), 20134821: (1, 26), 20201615: (1, 28),
                   20201617: (1, 30)}
    for guid, want in sorted(want_owners.items()):
        if owner.get(guid) != want:
            problems.append(f'the spawn {guid} is owned by {owner.get(guid)}, not leg 1 seq {want[1]}')

    # (3) every patroller stand pull has its stand as the move right before it, and the no-walk flag; group 8 keeps the plain flag
    for seq in DMN_RAMP_PATROL_SEQS:
        r, prev = rows[(1, seq)], rows.get((1, seq - 1))
        if prev is None or prev['kind'] != 'move':
            problems.append(f'leg 1 seq {seq} is a stand pull with no plain move right before it')
        elif dmn_xyz(prev) == dmn_xyz(r):
            problems.append(f'leg 1 seq {seq} pulls from its own stand point')
        if int(r['flags']) != DMN_RAMP_PATROL_FLAGS:
            problems.append(f'leg 1 seq {seq} flags are {r["flags"]}, not {DMN_RAMP_PATROL_FLAGS} (stand pull + no walk)')
    if int(rows[(1, 35)]['flags']) != DMN_STAND_PULL:
        problems.append(f'leg 1 seq 35 flags are {rows[(1, 35)]["flags"]}, not {DMN_STAND_PULL}')
    if rows[(1, 34)]['kind'] != 'move':
        problems.append('leg 1 seq 34 is not the move stand of group 8\'s stand pull')

    # (4) plan_clearance over the whole plan: the error count falls, and the rows this migration writes add only the documented
    # patrols-first findings (the six patroller pulls' fallback walks and their joins, and walk 16's own Fengus lane)
    after_f = PC.clearance_findings(rows, units, 429)
    before_f = PC.clearance_findings(before_rows, before_units, 429)
    after_e = [f for f in after_f if f.level == 'error']
    before_e = [f for f in before_f if f.level == 'error']
    scope = PC.scope_rows((1, 13, 36))
    scoped_after = [f for f in after_f if scope((f.leg, f.seq))]
    scoped_before = [f for f in before_f if scope((f.leg, f.seq))]
    print(f'   plan_clearance: {len(after_e)} errors / {len(after_f) - len(after_e)} warnings after, '
          f'{len(before_e)} errors / {len(before_f) - len(before_e)} warnings before; leg 1:13-36 '
          f'{sum(1 for f in scoped_after if f.level == "error")} / {sum(1 for f in scoped_before if f.level == "error")} errors after / before')
    if len(after_e) > len(before_e):
        problems.append(f'plan_clearance finds {len(after_e)} errors, more than the {len(before_e)} the plan had')
    documented = []
    for f in after_e:
        if f.leg != 1 or not 16 <= f.seq <= 35:
            continue
        if rows[(1, f.seq)]['kind'] in ('pull', 'boss'):
            documented.append(f)   # a stand pull's fallback walk and its joins: the no-walk flag pauses instead
            continue
        prev = rows.get((1, f.seq - 1))
        fallback = (prev is not None and prev['kind'] in ('pull', 'boss') and int(prev['flags']) & 16777216)
        if f.seq == 16 and f.kind == 'lane' and f.ident == DMN_RAMP_FENGUS_LANE:
            documented.append(f)   # walk 16 starts on Guard Fengus's lane, the next pull's own
        elif fallback and f.what == 'walk':
            documented.append(f)   # the stand -> row-point fallback walk of the pull before it
        else:
            problems.append(f'plan_clearance reports on a move or rest row of this migration: {f.text}')
    for f in documented:
        print(f'   documented ({f.level}, {f.what} {f.kind} {f.ident}): {f.text}')

    # (5) the migration applied twice is the final plan, and its text fits the tables' columns
    def plan_sig(rs, us):
        sig = [tuple((c, u[c]) for c in sorted(u)) for u in us]
        return ({k: tuple(sorted(v.items())) for k, v in rs.items()}, sorted(sig, key=str))

    once = apply_migration(before_rows, before_units, text, 'dire_maul_north', source=DMN_RAMP_PATROLS_FIRST_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_RAMP_PATROLS_FIRST_FIX)
    if plan_sig(*once) != plan_sig(rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if plan_sig(*twice) != plan_sig(*once):
        problems.append('the migration is not idempotent')
    table = P.parse_sql(text)
    for (t, c), w in WIDTH.items():
        for r in table.get(t, (None, []))[1]:
            if c in r and isinstance(r[c], str) and len(r[c]) > w:
                problems.append(f'{t}.{c} is {len(r[c])} characters (column {w}): {r[c][:40]}...')
    return problems


def test_dire_maul_north_ramp_stands_sight():
    """dmn-r14: the live run dmn-r13a-0713 (level 58, from global 71) paused at global step 91 (leg 1 seq 24, the Brute
    20134835 pulled from S2a) and step 93 (leg 1 seq 26, the Brute 20134821 pulled from S2b) with "cannot be shot from the stand
    (it never came into shot (28.5 yd) or sight in 205/228 s [lap 164/183 s])": the ramp stands sit below the ledge (z 5.6 and
    8.2 against its 11.2) and its lip hides the y 296-298 edge, so the stand pulls could never fire. The resumed plain pull
    walked the tank 69.9 yd beside group 8's Mastiffs and the party wiped (7 deaths).

    * the five stand rows move up: seq 23 to S2b (19.2 yd from its Brute's lane 801348350, in sight of its node 388.7 305.2),
      seq 25/27/29 and the seq 31 rest to T 393.333 320.0 9.905 (21.8 / 23.7 / 23.1 yd from the three other edge lanes); every
      other step and unit row is unchanged, nothing is added (181 steps / 73 pulls / 235 unit rows);
    * at each stand pull's stand the row's own lane keeps its measured distance (>= 19.0 / 21.5 / 23.0 / 23.0 yd), every other
      living edge lane >= 23 yd and every living pack unit >= 25 yd, and the six patrollers keep their owners;
    * plan_clearance adds no error but the documented sight exception (the stand findings on the three T lanes and S2b's lane);
    * the migration applies twice to the same rows, and S2b and T are in the mesh list within 1.0 yd."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_RAMP_STANDS_SIGHT_FIX)
    if not os.path.exists(path):
        return [f'{DMN_RAMP_STANDS_SIGHT_FIX} is missing: the ramp stands cannot see the ledge edge']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north', skip='ramp_rests')
    before_rows, before_units = final_plan('dire_maul_north', skip=('ramp_rests', 'ramp_stands_sight'))

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the five rows as the migration's table has them, and nothing else moved
    want_rows = {
        23: ('move', 0, DMN_RAMP_S2B, 0, 0, 0, '',
             'ramp stand for the Brute 20134835: 19.2 yd from its lane 801348350 and in sight of its node 388.7 305.2 '
             '(dmn-r13a-0713 LOS); 25.8+ yd from the other edge lanes'),
        25: ('move', 0, DMN_RAMP_STAND_T, 0, 0, 0, '',
             'ramp stand for the three other ledge-edge Brutes, 1.7 yd above the old 393.3 324.0 that saw none of the y 296-298 '
             'edge (dmn-r13a-0713): 21.8/23.7/23.1 yd from lanes 801348210/802016150/802016170'),
        27: ('move', 0, DMN_RAMP_STAND_T, 0, 0, 0, '', 'ramp stand for the Brute 20201615'),
        29: ('move', 0, DMN_RAMP_STAND_T, 0, 0, 0, '', 'ramp stand for the Brute 20201617'),
    }
    for seq, (kind, entry, point, radius, param, flags, entries, comment) in sorted(want_rows.items()):
        r = rows.get((1, seq))
        if r is None:
            problems.append(f'leg 1 seq {seq} is missing')
            continue
        if r['kind'] != kind:
            problems.append(f'leg 1 seq {seq} is a {r["kind"]}, not a {kind}')
        if int(r['entry']) != entry:
            problems.append(f'leg 1 seq {seq} entry is {r["entry"]}, not {entry}')
        for col, want in (('x', point[0]), ('y', point[1]), ('z', point[2]), ('radius', radius), ('item', 0),
                          ('param', param), ('flags', flags), ('timeout_s', 0), ('door', 0)):
            if not close(r.get(col), want):
                problems.append(f'leg 1 seq {seq} {col} is {r.get(col)!r}, not {want!r}')
        if str(r.get('entries')) != entries:
            problems.append(f'leg 1 seq {seq} entries are {r.get("entries")!r}, not {entries!r}')
        if str(r.get('comment')) != comment:
            problems.append(f'leg 1 seq {seq} comment is {r.get("comment")!r}, not {comment!r}')
    rest = rows.get((1, 31))
    if rest is None:
        problems.append('leg 1 seq 31 (the rest before group 8) is missing')
    else:
        for col in ('kind', 'entry', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'comment', 'door'):
            if not close(rest.get(col), before_rows[(1, 31)].get(col)):
                problems.append(f'leg 1 seq 31 {col} is {rest.get(col)!r}, the plan without this migration has '
                                f'{before_rows[(1, 31)].get(col)!r}')
        for col, want in (('x', DMN_RAMP_STAND_T[0]), ('y', DMN_RAMP_STAND_T[1]), ('z', DMN_RAMP_STAND_T[2])):
            if not close(rest.get(col), want):
                problems.append(f'leg 1 seq 31 {col} is {rest.get(col)!r}, not {want!r}')
    rewritten = {(1, s) for s in (23, 25, 27, 29, 31)}
    for k in sorted(set(rows) | set(before_rows)):
        if k in rewritten:
            continue
        if rows.get(k) != before_rows.get(k):
            problems.append(f'leg {k[0]} seq {k[1]} changed, though it is outside the five rows this migration rewrites')

    def unit_sig(u):
        return tuple((c, u[c]) for c in sorted(u))

    if sorted(map(str, (unit_sig(u) for u in units))) != sorted(map(str, (unit_sig(u) for u in before_units))):
        problems.append('a unit row changed, though the migration rewrites step rows only')
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    if len(rows) != 181 or pulls != 73 or len(units) != 235:
        problems.append(f'the final plan is {len(rows)} steps / {pulls} pulls / {len(units)} unit rows, not 181 / 73 / 235')
    counts = header_counts(path, 'dire_maul_north')
    if counts != (5, 181, 73, 235):
        problems.append(f'the migration header counts {counts}, the final plan is (5, 181, 73, 235)')
    probe = dmn_mesh_probe()
    if probe is None:
        problems.append('forever/data/dire-maul-north-mesh-points.tsv is missing')
    else:
        for pt in (DMN_RAMP_S2B, DMN_RAMP_STAND_T):
            hit = [e for e in probe if e[0] == 'move' and all(abs(a - b) <= 0.0015 for a, b in zip(e[1], pt))]
            if not hit:
                problems.append(f'the stand {pt} is not in the mesh list')
            elif min(e[2] for e in hit) > 1.0:
                problems.append(f'the stand {pt} is {min(e[2] for e in hit):.2f} yd off the mesh (over 1.0)')

    # (2) liveness and distance at each stand pull's stand, with the helper's own owner map and geometry (2D, one floor, dz 8)
    spawns, paths = P.read_spawns(429)
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)
    by_guid = {s['guid']: s for s in spawns}
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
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
    packs = [s for s in spawns if not s['path'] or s['path'] not in paths]

    def alive(o, q):
        return o is None or o > q

    def point_unit_yd(p, s):
        return PC._seg_point_z((s['x'], s['y'], s['z']), p, p, 8.0)

    def point_lane_yd(p, pid):
        return min(PC._seg_point_z(p, a, b, 8.0) for a, b in lane_segs[pid])

    for seq, (own_lane, own_floor) in sorted(DMN_RAMP_STAND_SIGHT_YD.items()):
        q = (1, seq)
        stand_row = rows.get((1, seq - 1))
        if stand_row is None or stand_row['kind'] != 'move':
            problems.append(f'leg 1 seq {seq} has no plain move before it as its stand')
            continue
        stand = dmn_xyz(stand_row)
        own_lanes = sorted({by_guid[g]['path'] for g in per_row.get(q, []) if g in by_guid and by_guid[g]['path']})
        if own_lanes != [own_lane]:
            problems.append(f'leg 1 seq {seq} owns the lanes {own_lanes}, not {own_lane}')
        if own_lane in lane_segs:
            d = point_lane_yd(stand, own_lane)
            if d < own_floor:
                problems.append(f'leg 1 seq {seq} stands {d:.1f} yd from its own lane {own_lane} (under {own_floor:.1f})')
        others = sorted((point_lane_yd(stand, pid), pid) for pid in lane_segs
                        if pid not in own_lanes and alive(lane_end.get(pid), q))
        near_u = sorted((point_unit_yd(stand, s), s['guid'], s['entry'])
                        for s in packs if alive(owner.get(s['guid']), q))
        print(f'   leg 1 seq {seq} stand {stand[0]:.2f} {stand[1]:.2f} {stand[2]:.2f}: own lane {own_lane} '
              f'{point_lane_yd(stand, own_lane) if own_lane in lane_segs else float("inf"):.1f} yd; nearest living lane '
              f'{others[0][0] if others else float("inf"):.1f} yd ({others[0][1] if others else None}); nearest living unit '
              f'{near_u[0][0] if near_u else float("inf"):.1f} yd ({near_u[0][2] if near_u else None})')
        for d, pid in others:
            if d < DMN_RAMP_STAND_OTHER_YD:
                problems.append(f'leg 1 seq {seq} stands {d:.1f} yd from the living edge lane {pid} '
                                f'(under {DMN_RAMP_STAND_OTHER_YD:.0f})')
        for d, guid, entry in near_u:
            if d < DMN_RAMP_STAND_UNIT_YD:
                problems.append(f'leg 1 seq {seq} stands {d:.1f} yd from the living {entry} {guid} '
                                f'(under {DMN_RAMP_STAND_UNIT_YD:.0f})')
    for guid, want in {20134835: (1, 24), 20134821: (1, 26), 20201615: (1, 28), 20201617: (1, 30), 20084379: (1, 17),
                       20201698: (1, 19)}.items():
        if owner.get(guid) != want:
            problems.append(f'the spawn {guid} is owned by {owner.get(guid)}, not leg 1 seq {want[1]}')

    # (3) every stand pull has its plain move right before it, at its stand
    for seq, stand in ((24, DMN_RAMP_S2B), (26, DMN_RAMP_STAND_T), (28, DMN_RAMP_STAND_T), (30, DMN_RAMP_STAND_T)):
        prev = rows.get((1, seq - 1))
        if prev is None or prev['kind'] != 'move':
            problems.append(f'leg 1 seq {seq} is a stand pull with no plain move right before it')
        elif not all(close(a, b) for a, b in zip(dmn_xyz(prev), stand)):
            problems.append(f'leg 1 seq {seq} pulls from {dmn_xyz(prev)}, not from its stand {stand}')

    # (4) plan_clearance over the whole plan: the only new errors are the documented sight exception (the stand rows of the
    # four stand pulls, on the lanes they stand closest to)
    after_f = PC.clearance_findings(rows, units, 429)
    before_f = PC.clearance_findings(before_rows, before_units, 429)
    after_e = [f for f in after_f if f.level == 'error']
    before_e = [f for f in before_f if f.level == 'error']

    def sight_exception(f):
        return (f.what == 'stand' and f.kind == 'lane' and f.leg == 1 and f.seq in (23, 25, 27, 29)
                and f.ident in DMN_RAMP_EDGE_LANES)

    documented = [f for f in after_e if sight_exception(f)]
    unexplained = [f for f in after_e if not sight_exception(f)]
    print(f'   plan_clearance: {len(after_e)} errors / {len(after_f) - len(after_e)} warnings after, '
          f'{len(before_e)} errors / {len(before_f) - len(before_e)} warnings before; {len(documented)} documented')
    for f in documented:
        print(f'   documented ({f.level}, {f.what} {f.kind} {f.ident}, {f.yd:.1f} yd): {f.text}')
    if len(unexplained) > len(before_e):
        problems.append(f'plan_clearance finds {len(unexplained)} errors outside the documented sight exception, more than '
                        f'the {len(before_e)} the plan had')
    before_texts = {(f.leg, f.seq, f.what, f.kind, f.ident, f.text) for f in before_e}
    for f in unexplained:
        if (f.leg, f.seq, f.what, f.kind, f.ident, f.text) not in before_texts:
            problems.append(f'plan_clearance reports a new finding outside the documented sight exception: {f.text}')

    # (5) the migration applied twice is the final plan, and its text fits the tables' columns
    def plan_sig(rs, us):
        sig = [tuple((c, u[c]) for c in sorted(u)) for u in us]
        return ({k: tuple(sorted(v.items())) for k, v in rs.items()}, sorted(sig, key=str))

    once = apply_migration(before_rows, before_units, text, 'dire_maul_north', source=DMN_RAMP_STANDS_SIGHT_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_RAMP_STANDS_SIGHT_FIX)
    if plan_sig(*once) != plan_sig(rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if plan_sig(*twice) != plan_sig(*once):
        problems.append('the migration is not idempotent')
    table = P.parse_sql(text)
    for (t, c), w in WIDTH.items():
        for r in table.get(t, (None, []))[1]:
            if c in r and isinstance(r[c], str) and len(r[c]) > w:
                problems.append(f'{t}.{c} is {len(r[c])} characters (column {w}): {r[c][:40]}...')
    return problems


def test_dire_maul_north_ramp_rests():
    """dmn-r15: the live run dmn-r14a-1018 (level 58, from global 71) pulled the ledge-edge Brutes' stand pulls half-healed.
    Global 91 (leg 1 seq 24, the Brute 20134835 from S2b) pulled after a 337 s patrol wait and fought at "party min 64 %"; the
    rogue ran 60 yd east and died to a group-8 Gordok Mastiff. Global 93 (leg 1 seq 26 before this file, seq 27 here, the Brute
    20134821 from T) pulled 4 s after the rogue was raised by the teleport; the stand held 20 s, then the member-hit release took
    the fight down onto the ledge and five Brute formations and two Mage-Lords joined: a wipe, 18 deaths, 2 back-off pauses.

    * a rest at S2b before each of the three remaining ledge-edge Brute stand pulls (new seq 25, 29, 33), the 4.4 yd hop up to T
      and back down between them, every old row from seq 25 on moved five seqs up unchanged;
    * the plan is 186 steps / 73 pulls / 235 unit rows, its header equals the replayed rows;
    * at every rest the living ledge laps are 26.0 / 27.9 / 27.3 yd away (the ring Brutes' 39.8 / 40.0 beyond), and the same rest
      at T would sit 23.8 / 23.1 yd from the laps of the Brutes 20201615 / 20201617: T is 25.0 yd short of the last two, so the
      rest belongs at S2b;
    * the migration applies twice to the same rows."""
    problems = []
    path = os.path.join(ROOT, 'sql', 'world', DMN_RAMP_RESTS_FIX)
    if not os.path.exists(path):
        return [f'{DMN_RAMP_RESTS_FIX} is missing: the ledge-edge Brute stand pulls start half-healed']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_north')
    before_rows, before_units = final_plan('dire_maul_north', skip='ramp_rests')

    def close(a, b):
        try:
            return abs(float(a) - float(b)) <= 0.0015
        except (TypeError, ValueError):
            return str(a) == str(b)

    # (1) the five new rows, and every moved leg 1 row is the one the plan without this file has five seqs lower
    want_rows = {
        25: ('rest', 0, DMN_RAMP_S2B, 0, 0, DMN_REST_FULL, '',
             'rest to the full lines at S2b before the Brute 20134821 (dmn-r14a-1018: pulled 4 s after a raise at party '
             'min 64 %); 26.0+ yd from every live edge lap'),
        28: ('move', 0, DMN_RAMP_S2B, 0, 0, 0, '',
             'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)'),
        29: ('rest', 0, DMN_RAMP_S2B, 0, 0, DMN_REST_FULL, '', 'rest to the full lines at S2b before the Brute 20201615'),
        32: ('move', 0, DMN_RAMP_S2B, 0, 0, 0, '',
             'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)'),
        33: ('rest', 0, DMN_RAMP_S2B, 0, 0, DMN_REST_FULL, '', 'rest to the full lines at S2b before the Brute 20201617'),
    }
    for seq, (kind, entry, point, radius, param, flags, entries, comment) in sorted(want_rows.items()):
        r = rows.get((1, seq))
        if r is None:
            problems.append(f'leg 1 seq {seq} is missing')
            continue
        if r['kind'] != kind:
            problems.append(f'leg 1 seq {seq} is a {r["kind"]}, not a {kind}')
        if int(r['entry']) != entry:
            problems.append(f'leg 1 seq {seq} entry is {r["entry"]}, not {entry}')
        for col, want in (('x', point[0]), ('y', point[1]), ('z', point[2]), ('radius', radius), ('item', 0),
                          ('param', param), ('flags', flags), ('timeout_s', 0), ('door', 0)):
            if not close(r.get(col), want):
                problems.append(f'leg 1 seq {seq} {col} is {r.get(col)!r}, not {want!r}')
        if str(r.get('entries')) != entries:
            problems.append(f'leg 1 seq {seq} entries are {r.get("entries")!r}, not {entries!r}')
        if str(r.get('comment')) != comment:
            problems.append(f'leg 1 seq {seq} comment is {r.get("comment")!r}, not {comment!r}')

    def units_by(us):
        out = {}
        for u in us:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        for k in out:
            out[k].sort(key=lambda u: int(u['idx']))
        return out

    after_by, before_by = units_by(units), units_by(before_units)

    def moved_seq(seq):
        """The seq the plan without this file's leg 1 row takes here: +1 before the first inserted rest, +3 before the
        second, +5 from old seq 29 on."""
        if seq <= 26:
            return seq + 1
        if seq <= 28:
            return seq + 3
        return seq + 5

    if sorted(k[1] for k in rows if k[0] == 1 and k[1] >= 25) != list(range(25, 67)):
        problems.append('leg 1 seqs from 25 do not run 25..66')
    for seq in range(25, 62):
        after, was = rows.get((1, moved_seq(seq))), before_rows.get((1, seq))
        if was is None:
            problems.append(f'the plan without this file has no leg 1 seq {seq}')
            continue
        if after is None:
            problems.append(f'leg 1 seq {moved_seq(seq)} is missing (the plan without this file has it at seq {seq})')
        else:
            for col in sorted(set(after) | set(was)):
                if col != 'seq' and not close(after.get(col), was.get(col)):
                    problems.append(f'leg 1 seq {moved_seq(seq)} {col} is {after.get(col)!r}, the plan without this file '
                                    f'has {was.get(col)!r} at seq {seq}')
        got, had = after_by.get((1, moved_seq(seq)), []), before_by.get((1, seq), [])
        if len(got) != len(had):
            problems.append(f'leg 1 seq {moved_seq(seq)} has {len(got)} unit rows, the plan without this file has '
                            f'{len(had)} at seq {seq}')
            continue
        for a, b in zip(got, had):
            for col in sorted(a):
                if col != 'seq' and not close(a.get(col), b.get(col)):
                    problems.append(f'leg 1 seq {moved_seq(seq)} unit {a.get("idx")} {col} is {a.get(col)!r}, '
                                    f'was {b.get(col)!r} at seq {seq}')
    for seq in range(25):
        if rows.get((1, seq)) != before_rows.get((1, seq)):
            problems.append(f'leg 1 seq {seq} changed, though this migration rewrites the rows from seq 25 on')
        if [(int(u['idx']), u.get('entry'), u.get('role'), u.get('comment')) for u in after_by.get((1, seq), [])] != \
                [(int(u['idx']), u.get('entry'), u.get('role'), u.get('comment')) for u in before_by.get((1, seq), [])]:
            problems.append(f'the unit rows of leg 1 seq {seq} changed, though this migration rewrites the rows from seq 25 on')
    for leg in (0, 2, 3, 4):
        if {k: v for k, v in rows.items() if k[0] == leg} != {k: v for k, v in before_rows.items() if k[0] == leg}:
            problems.append(f'leg {leg} changed, though this migration rewrites leg 1 only')
        if sorted(tuple((c, u[c]) for c in sorted(u)) for u in units if int(u['leg']) == leg) != \
                sorted(tuple((c, u[c]) for c in sorted(u)) for u in before_units if int(u['leg']) == leg):
            problems.append(f'the unit rows of leg {leg} changed, though this migration rewrites leg 1 only')
    legs = len({k[0] for k in rows})
    pulls = sum(1 for r in rows.values() if r['kind'] == 'pull')
    counts = header_counts(path, 'dire_maul_north')
    if (legs, len(rows), pulls, len(units)) != (5, 186, 73, 235):
        problems.append(f'the final plan is {legs} legs / {len(rows)} steps / {pulls} pulls / {len(units)} unit rows, '
                        f'not 5 / 186 / 73 / 235')
    if counts != (legs, len(rows), pulls, len(units)):
        problems.append(f'the migration header counts {counts}, the replayed plan is ({legs}, {len(rows)}, {pulls}, '
                        f'{len(units)})')

    # (2) each rest two rows before a stand pull, with the plain move to T in between; the Brute 20134835's pull is untouched
    for seq, brute in sorted(DMN_RAMP_REST_SEQS.items()):
        pull, move, rest = rows.get((1, seq)), rows.get((1, seq - 1)), rows.get((1, seq - 2))
        if pull is None or pull['kind'] != 'pull' or int(pull['flags']) != DMN_RAMP_PATROL_FLAGS or \
                str(pull['entries']) != '11441':
            problems.append(f'leg 1 seq {seq} is not the stand pull (flags {DMN_RAMP_PATROL_FLAGS}, entry 11441) of the '
                            f'Brute {brute}')
        if move is None or move['kind'] != 'move' or int(move['flags']) != 0:
            problems.append(f'leg 1 seq {seq - 1} is not a plain move flags 0 (AuthoredApproach) before the pull')
        elif not all(close(a, b) for a, b in zip(dmn_xyz(move), DMN_RAMP_STAND_T)):
            problems.append(f'leg 1 seq {seq - 1} is at {dmn_xyz(move)}, not the stand T {DMN_RAMP_STAND_T}')
        if rest is None or rest['kind'] != 'rest' or int(rest['flags']) != DMN_REST_FULL:
            problems.append(f'leg 1 seq {seq - 2} is not a rest with flags exactly {DMN_REST_FULL} two rows before the pull')
        elif not all(close(a, b) for a, b in zip(dmn_xyz(rest), DMN_RAMP_S2B)):
            problems.append(f'leg 1 seq {seq - 2} rests at {dmn_xyz(rest)}, not at S2b {DMN_RAMP_S2B}')
    if rows.get((1, 24)) != before_rows.get((1, 24)):
        problems.append('leg 1 seq 24 (the Brute 20134835\'s stand pull) changed')
    first = rows.get((1, 25))
    if first is None or first['kind'] != 'rest' or int(first['flags']) != DMN_REST_FULL or \
            not all(close(a, b) for a, b in zip(dmn_xyz(first), DMN_RAMP_S2B)):
        problems.append('leg 1 seq 25 is not a rest at S2b')

    # (3) every living spawn (within 8 yd of height) and every segment of every living patrol lap is 25 yd from each rest
    spawns, paths = P.read_spawns(429)
    by_guid = {s['guid']: s for s in spawns}
    plan_entries = set()
    for r in rows.values():
        if r['kind'] not in ('pull', 'boss'):
            continue
        if int(r['entry']):
            plan_entries.add(int(r['entry']))
        for e in str(r['entries']).split(','):
            e = e.strip()
            if e.isdigit():
                plan_entries.add(int(e))

    def unit_spawn(u):
        best = None
        for s in spawns:
            if s['entry'] != int(u['entry']):
                continue
            d = math.dist((s['x'], s['y'], s['z']), (float(u['x']), float(u['y']), float(u['z'])))
            if d <= 0.6 and (best is None or d < best[0]):
                best = (d, s['guid'])
        return best[1] if best else None

    pulled = {}
    for u in units:
        g = unit_spawn(u)
        if g is None:
            continue
        r = rows.get((int(u['leg']), int(u['seq'])))
        if r is not None and r['kind'] in ('pull', 'boss'):
            pulled.setdefault((int(u['leg']), int(u['seq'])), set()).add(g)
    used = {s['guid'] for s in spawns if s['entry'] in plan_entries}

    def alive_at(q):
        before, after = set(), set()
        for key, guids in pulled.items():
            (before if key < q else after).update(guids)
        return after | (used - before)

    def seg3d(p, a, b):
        ax, ay, az = a
        dx, dy, dz = b[0] - ax, b[1] - ay, b[2] - az
        ln = dx * dx + dy * dy + dz * dz
        t = 0.0 if ln == 0 else ((p[0] - ax) * dx + (p[1] - ay) * dy + (p[2] - az) * dz) / ln
        t = max(0.0, min(1.0, t))
        return math.dist(p, (ax + t * dx, ay + t * dy, az + t * dz))

    def rest_clearance(point, q):
        """(yd, 'spawn'|'lane', who) of every living spawn within 8 yd of height and every segment of every living patrol
        lap that is under DMN_RAMP_CLEAR_YD from `point`."""
        out = []
        alive = alive_at(q)
        for g in sorted(alive):
            s = by_guid[g]
            if abs(s['z'] - point[2]) > 8.0:
                continue
            d = math.dist((s['x'], s['y'], s['z']), point)
            if d < DMN_RAMP_CLEAR_YD:
                out.append((d, 'spawn', f'{s["entry"]} {g}'))
        lanes = {by_guid[g]['path'] for g in alive if by_guid[g]['path'] in paths and paths[by_guid[g]['path']]}
        for pid in sorted(lanes):
            d = min(seg3d(point, a, b) for a, b in PC._segments(paths[pid], closed=True))
            if d < DMN_RAMP_CLEAR_YD:
                out.append((d, 'lane', pid))
        return out

    for seq in DMN_RAMP_RESTS:
        rest = rows.get((1, seq))
        if rest is None or rest['kind'] != 'rest':
            problems.append(f'leg 1 seq {seq} is not a rest')
            continue
        point = dmn_xyz(rest)
        alive = alive_at((1, seq))
        live_lanes = {by_guid[g]['path'] for g in alive if by_guid[g]['path'] in paths and paths[by_guid[g]['path']]}
        nearest = min(((min(seg3d(point, a, b) for a, b in PC._segments(paths[pid], closed=True)), pid)
                       for pid in live_lanes), default=(float('inf'), None))
        print(f'   leg 1 seq {seq} rest {point[0]:.2f} {point[1]:.2f} {point[2]:.2f}: {len(alive)} living spawns, '
              f'nearest lap {nearest[1]} {nearest[0]:.1f} yd')
        for d, what, who in rest_clearance(point, (1, seq)):
            problems.append(f'leg 1 seq {seq} rest {point} is {d:.1f} yd from the living {what} {who} '
                            f'(under {DMN_RAMP_CLEAR_YD:.0f})')

    # (4) the same check at T for the rest at seq 29 fails on the laps of the Brutes 20201615 / 20201617: T is why the rest is
    # at S2b, not at the stand the pull is shot from
    at_t = rest_clearance(DMN_RAMP_STAND_T, (1, 29))
    lanes_at_t = {who: d for d, what, who in at_t if what == 'lane'}
    print(f'   leg 1 seq 29 at T {DMN_RAMP_STAND_T}: ' +
          ', '.join(f'{what} {who} {d:.1f} yd' for d, what, who in sorted(at_t) or [(0, 'none', '')]))
    for pid, want in ((802016150, 23.8), (802016170, 23.1)):
        if pid not in lanes_at_t:
            problems.append(f'the lap {pid} is {DMN_RAMP_CLEAR_YD:.0f}+ yd from T at leg 1 seq 29: the test cannot show why '
                            f'the rest is at S2b')
        elif abs(lanes_at_t[pid] - want) > 0.15:
            problems.append(f'the lap {pid} is {lanes_at_t[pid]:.1f} yd from T at leg 1 seq 29, not {want} yd')
    if not at_t:
        problems.append('the rest at T is clear, though the S2b rest exists because T sits 23.8 / 23.1 yd from two living '
                        'edge laps')

    # (5) the migration applied twice is the final plan
    def plan_sig(rs, us):
        sig = [tuple((c, u[c]) for c in sorted(u)) for u in us]
        return ({k: tuple(sorted(v.items())) for k, v in rs.items()}, sorted(sig, key=str))

    once = apply_migration(before_rows, before_units, text, 'dire_maul_north', source=DMN_RAMP_RESTS_FIX)
    twice = apply_migration(once[0], once[1], text, 'dire_maul_north', source=DMN_RAMP_RESTS_FIX)
    if plan_sig(*once) != plan_sig(rows, units):
        problems.append('applying the migration to the plan without it does not give the final plan')
    if plan_sig(*twice) != plan_sig(*once):
        problems.append('the migration is not idempotent')
    return problems

def main():
    test_reanchor_rules()
    print('re-anchor rules: PASS')
    if not PLAN_FILES:
        print('FAIL: no plan files found')
        return 1
    if shutil.which('g++') is None:
        print('FAIL: g++ is needed for the loader and start checks')
        return 1
    files = shipped()
    missing = sorted(set(EXPECTED_MAPS) - set(files))
    extra = sorted(set(files) - set(EXPECTED_MAPS))
    bad = 0
    for name, (path, map_id) in sorted(files.items()):
        got, n, errs = check(path, map_id)
        print(f"{got}: {n} unit rows, map {map_id}, {'PASS' if not errs else 'FAIL'}")
        for e in errs[:10]:
            print('   ', e)
        bad += bool(errs)
    print('missing plans:', ', '.join(missing) or 'none')
    print('plans not on the reference:', ', '.join(extra) or 'none')
    bad += bool(missing)
    with tempfile.TemporaryDirectory() as work:
        problem = run_rows_loader(files, work)
        print('loader rows:', 'PASS' if not problem else 'FAIL')
        if problem:
            print('   ', problem)
            bad += 1
        problem = run_start(files, work)
        print('first leg starts:', 'PASS' if not problem else 'FAIL')
        if problem:
            print('   ', problem)
            bad += 1
        problems = test_unfightable_boss(files, work)
        print('unfightable boss:', 'PASS' if not problems else 'FAIL')
        for problem in problems:
            print('   ', problem)
        bad += bool(problems)
        problems = test_blackfathom_entry_walk(files, work)
        print('blackfathom entry walk:', 'PASS' if not problems else 'FAIL')
        for problem in problems:
            print('   ', problem)
        bad += bool(problems)
        problems = test_cathedral_clears_its_way_in(files, work)
        print('cathedral way in:', 'PASS' if not problems else 'FAIL')
        for problem in problems:
            print('   ', problem)
        bad += bool(problems)
        for problem in test_from_steps_reproduces(files, work):
            print('reproduce:', problem)
            bad += 1
    problem = test_zulfarrak_trigger_is_armed_by_the_shipped_migrations()
    print('zulfarrak trigger:', 'PASS' if not problem else 'FAIL')
    if problem:
        print('   ', problem)
        bad += 1
    problems = test_zulfarrak_leg9_and_chest_fix()
    print('zulfarrak leg 9 and chest fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_sludge_fix()
    print('maraudon_orange sludge fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_vines_fix()
    print('maraudon_orange vines fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_lake_hydras()
    print('maraudon orange lake hydras:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_rotgrip_dry()
    print('maraudon orange rotgrip dry:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_rest_rows()
    print('maraudon orange rest rows:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_group12_stand()
    print('maraudon orange group 12 stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_orange_leg1_rest_off_lasher()
    print('maraudon orange leg 1 rest off the lasher:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_swim_rows()
    print('blackfathom swim rows:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_serrakis_swim_route()
    print('blackfathom Old Serra\'kis swim route:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_sarevess_way_back()
    print('blackfathom Sarevess way back:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_ledge_way_back()
    print('blackfathom ledge way back:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_threshfin_moves()
    print('blackfathom threshfin moves:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_serrakis_left()
    print('blackfathom serrakis left:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_ledge_wait()
    print('blackfathom ledge wait:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_pool_edge_move()
    print('blackfathom pool edge move:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_stand_pulls()
    print('blackfathom stand pulls:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_blackfathom_spur_skip()
    print('blackfathom spur skip:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_uldaman_galgann_stand_pull()
    print('uldaman galgann stand pull:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_uldaman_archaedas_hold_spot()
    print('uldaman archaedas hold spot:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_uldaman_keepers_door_split()
    print('uldaman keepers door split:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_uldaman_corner_stand_lane_steward()
    print('uldaman corner stand lane steward:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_stairs_fix()
    print('zulfarrak stairs fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_witch_doctor_one_owner()
    print('zulfarrak witch doctor one owner:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_stairs_event()
    print('zulfarrak stairs event:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_weegli_wait()
    print('zulfarrak weegli wait:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_quest_only_chests()
    print('zulfarrak quest-only chests:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_crew_guard()
    print('zulfarrak crew guard:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_stairs_base_wait_guards_only_pulled_spawns()
    print('zulfarrak stairs base wait guards:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_gnomeregan_ramp_walk_clear_1094()
    print('gnomeregan ramp walk clear:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_gnomeregan_group7_side_packs_1133()
    print('gnomeregan group 7 side packs:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_gnomeregan_side_packs_fallback()
    print('gnomeregan side packs fallback:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_razorfen_downs_leg2_start()
    print('razorfen_downs leg 2 start:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_razorfen_kraul_terrace_order()
    print('razorfen_kraul terrace order:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_stairs_wait_guards_owned_1054()
    print('zulfarrak stairs wait guards owned:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_foot_crew_guard()
    print('zulfarrak foot crew guard:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_plan_migration_strings_fit_their_columns()
    print('plan migration strings fit their columns:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_final_plans_have_loadable_timeouts()
    print('final plans have loadable timeouts:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_leg8_pull_group0()
    print('zulfarrak leg 8 pull group 0:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_live_fix()
    print('dire_maul_east live fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_camp_fix()
    print('dire_maul_east camp fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    applied_problems = test_applied_input_is_limited_to_its_plan()
    print('applied-input is limited to its plan:', 'PASS' if not applied_problems else 'FAIL')
    for problem in applied_problems:
        print('   ', problem)
    bad += bool(applied_problems)
    problems = test_shadowfang_keep_regenerates_from_applied_input()
    print('shadowfang_keep regenerates from the applied input:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    deleted_problems = test_shadowfang_keep_no_unit_on_a_deleted_spawn()
    print('shadowfang_keep no unit on a deleted spawn:', 'PASS' if not deleted_problems else 'FAIL')
    for problem in deleted_problems:
        print('   ', problem)
    bad += bool(deleted_problems)
    problems = test_maraudon_purple_approach_stands()
    print('maraudon_purple approach stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_lane_patrols()
    print('maraudon_purple lane patrols:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_rests_ambush_stand()
    print('maraudon purple rests ambush stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_floor_stand_lake()
    print('maraudon purple floor stand lake:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_lone_lurkers()
    print('maraudon purple lone lurkers:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_camps_first_rotgrip()
    print('maraudon purple camps first rotgrip:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_group55_stand()
    print('maraudon purple group 55 stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_undead_live_fix()
    print('stratholme_undead live fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_pulls_fix()
    print('stratholme_live pulls fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_malor()
    print('stratholme_live malor:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_pair_24()
    print('stratholme_live pair 24:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_horror_first()
    print('stratholme_live horror first:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_group37_rest_stand()
    print('stratholme_live group 37 rest/stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_timmy_summoned()
    print('stratholme_live timmy summoned:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_mouth_stand()
    print('stratholme_live mouth stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_live_fix()
    print('dire_maul_north live fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_entrance()
    print('dire_maul_north entrance:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_stands()
    print('dire_maul_north stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_loop_floor()
    print('dire_maul_north loop floor:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_slipkik_moves()
    print('dire_maul_north slipkik moves:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_group7_detour()
    print('dire_maul_north group7 detour:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_patrols_first()
    print('dire_maul_north patrols first:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_ramp_foot_stand()
    print('dire_maul_north ramp foot stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_courtyard_stands()
    print('dire_maul_north courtyard stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_patrols_before_group8()
    print('dire_maul_north patrols before group 8:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_kromcrush_rests()
    print('dire_maul_north Kromcrush rests:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_ramp_patrols_first()
    print('dire_maul_north ramp patrols first:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_ramp_stands_sight()
    print('dire_maul_north ramp stands sight:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_north_ramp_rests()
    print('dire_maul_north ramp rests:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    print('PASS' if not bad else f'FAIL ({bad} plans/checks)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
