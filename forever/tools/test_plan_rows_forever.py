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

ROOT = os.path.dirname(HERE)                  # .../forever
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
    for path in PLAN_FILES:
        text = open(path, encoding='utf-8').read()
        table = P.parse_sql(text)
        if 'ai_dungeon_plan' not in table:
            continue
        row = table['ai_dungeon_plan'][1][0]
        name = row['plan']
        if name not in out or path > out[name][0]:
            out[name] = (path, int(row['map']))
    return out


def read_plan(path):
    table = P.parse_sql(open(path, encoding='utf-8').read())
    return table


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


def zf_apply_fix(rows, units, text):
    """The zulfarrak step and unit rows after the fix migration: its DELETEs, its INSERTs, its UPDATE."""
    table = P.parse_sql(text)
    rows = {k: dict(v) for k, v in rows.items()}
    units = [dict(u) for u in units]
    for m in re.finditer(r"DELETE FROM `(ai_dungeon_step|ai_dungeon_step_unit)` WHERE `plan` = 'zulfarrak' AND `leg` = (\d+);",
                         text):
        leg = int(m.group(2))
        if m.group(1) == 'ai_dungeon_step':
            rows = {k: v for k, v in rows.items() if k[0] != leg}
        else:
            units = [u for u in units if int(u['leg']) != leg]
    for s in table.get('ai_dungeon_step', (None, []))[1]:
        rows[(int(s['leg']), int(s['seq']))] = dict(s)
    units += [dict(u) for u in table.get('ai_dungeon_step_unit', (None, []))[1]]
    for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `x` = ([-\d.]+), `y` = ([-\d.]+), `z` = ([-\d.]+),.*?"
                         r"WHERE `plan` = 'zulfarrak' AND `leg` = (\d+) AND `seq` = (\d+)", text, re.S):
        row = rows.get((int(m.group(4)), int(m.group(5))))
        if row is not None:
            row['x'], row['y'], row['z'] = m.group(1), m.group(2), m.group(3)
    return rows, units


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
    before, rows = zf_final_rows()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the event migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != set(ZF_EVENT_HOLDS):
        problems.append(f'the event migration writes rows {sorted(touched)}, not {sorted(ZF_EVENT_HOLDS)}')
    if zf_apply_updates(rows, text) != rows:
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
    """The rows after a migration's `UPDATE ai_dungeon_step SET `col` = number, ... WHERE plan, leg, seq, kind` statements."""
    rows = {k: dict(v) for k, v in rows.items()}
    for m in re.finditer(r"UPDATE `ai_dungeon_step` SET (.*?)\s+WHERE `plan` = 'zulfarrak' AND `leg` = (\d+) AND "
                         r"`seq` = (\d+) AND `kind` = '(\w+)';", text, re.S):
        row = rows.get((int(m.group(2)), int(m.group(3))))
        if row is None:
            continue
        assert row['kind'] == m.group(4), f'update of leg {m.group(2)} seq {m.group(3)} names kind {m.group(4)}'
        for col, val in re.findall(r"`(\w+)` = ([-\d.]+)", m.group(1)):
            row[col] = val
    return rows


def zf_final_rows():
    """(the plan file's rows, the rows after EVERY zulfarrak migration on the tree, in filename order): the plan file, then each
    other `*zulfarrak*.sql` file's DELETEs, INSERTs and UPDATEs (the leg 9 fix, the trigger, the stairs fix, and whatever a
    later one adds, e.g. a leg 8 change). An UPDATE of a row the applied plan does not have is skipped."""
    base = None
    later = []
    for path in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*zulfarrak*.sql'))):
        if path.endswith('_tortoisebots_plan_zulfarrak.sql'):
            table = read_plan(path)
            base = ({(int(s['leg']), int(s['seq'])): s for s in table['ai_dungeon_step'][1]},
                    [u for u in table['ai_dungeon_step_unit'][1]])
            later = []
        else:
            later.append(path)
    rows, units = base
    for path in later:
        text = open(path, encoding='utf-8').read()
        rows, units = zf_apply_fix(rows, units, text)
        rows = zf_apply_updates(rows, text)
    return base[0], rows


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
    before, rows = zf_final_rows()
    for m in re.finditer(r"\b(DELETE FROM|UPDATE|INSERT INTO)\s+`(\w+)`", text):
        if m.group(1) != 'UPDATE' or m.group(2) != 'ai_dungeon_step':
            problems.append(f'the stairs migration does more than UPDATE ai_dungeon_step: {m.group(1)} {m.group(2)}')
    touched = set((int(a), int(b)) for a, b in re.findall(r"`leg` = (\d+) AND `seq` = (\d+)", text))
    if touched != set(ZF_STAIRS_ROWS):
        problems.append(f'the stairs migration writes rows {sorted(touched)}, not {sorted(ZF_STAIRS_ROWS)}')
    if zf_apply_updates(rows, text) != rows:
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
        problems.append(f'move rows of the plan whose point is not in the mesh list (probe them and add them): {missing[:8]}')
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


def _sl_clearance(steps, units, hop_rows):
    """plan_clearance's findings on leg 0 before Timmy's boss row, the lane floors above applied."""
    import plan_clearance as PC
    # the checked part ends at the old plan's plain pull of group 39: groups 39-41 and the boss behind it are the old plan's
    timmy = min(k for k, r in steps.items() if k[0] == 0 and r['kind'] == 'boss')
    boss = _sl_tail_start(steps) or timmy
    waive = {}
    for (seq, pid), floor in SL_LANE_FLOOR.items():
        waive[(0, seq, 'lane', pid)] = (floor, SL_LANE_WHY[(seq, pid)])
    return PC.clearance_errors(steps, units, 329, hops={k: v[3] for k, v in hop_rows.items()}, waive=waive, neutral=SL_NEUTRAL,
                               scope=lambda q: q[0] == 0 and q < boss)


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


def test_plan_clearance_helper():
    """plan_clearance.clearance_errors (TBF #1004 round 2) on a tiny plan whose answers are known: a walk 5 yd from a living pack
    and a stand 12 yd off a living patrol lane are findings; the same rows after the pack and the patroller are pulled are not;
    a waiver holds only while the distance stays at its floor."""
    import plan_clearance as PC
    spawns = [dict(guid=1, entry=101, x=0.0, y=0.0, z=0.0, move=0, path=0), dict(guid=2, entry=102, x=100.0, y=0.0, z=0.0, move=0, path=0),
              dict(guid=3, entry=103, x=50.0, y=-30.0, z=0.0, move=1, path=7)]
    paths = {7: [(50.0, -30.0, 0.0), (50.0, 30.0, 0.0)]}
    row = lambda kind, x, y, flags=0: dict(kind=kind, x=x, y=y, z=0.0, flags=flags)
    unit = lambda seq, idx, entry, x, y: dict(leg=0, seq=seq, idx=idx, entry=entry, x=x, y=y, z=0.0)

    def plan(pull_first):
        steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('move', 5.0, -5.0), (0, 2): row('move', 40.0, 20.0),
                 (0, 3): row('rest', 40.0, 20.0, 1048576), (0, 4): row('pull', 100.0, 0.0, 8192)}
        steps[(0, 2)] = row('move', 40.0, 20.0)
        units = [unit(4, 0, 102, 100.0, 0.0)]
        if pull_first:   # pack 1 and the patroller are pulled by an earlier row of the plan
            steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('pull', 0.0, 0.0), (0, 2): row('pull', 50.0, -30.0)}
            steps.update({(0, 3): row('move', 5.0, -5.0), (0, 4): row('move', 40.0, 20.0), (0, 5): row('rest', 40.0, 20.0, 1048576),
                          (0, 6): row('pull', 100.0, 0.0, 8192)})
            units = [unit(1, 0, 101, 0.0, 0.0), unit(2, 0, 103, 50.0, -30.0), unit(6, 0, 102, 100.0, 0.0)]
        return steps, units
    run = lambda steps, units, **kw: PC.clearance_errors(steps, units, 0, spawn_data=(spawns, paths), **kw)
    problems = []
    steps, units = plan(False)
    errs = run(steps, units)
    if not any('seq 1 walk' in e and 'living 101 1 ' in e for e in errs):
        problems.append(f'a walk 5 yd from a living pack was not found: {errs}')
    if not any('seq 2 stand' in e and 'lane 7' in e for e in errs):
        problems.append(f'a stand 10 yd off a living lane was not found: {errs}')
    if any('102 2' in e for e in errs):
        problems.append('the stand pull\'s own pack was held to the stand rule')
    steps, units = plan(True)
    errs = run(steps, units)
    if errs:
        problems.append(f'the same rows after the pack and the patroller are pulled still have findings: {errs}')
    steps, units = plan(False)
    errs = run(steps, units, waive={(0, 2, 'lane', 7): (9.0, 'test'), (0, 1, 'pack', 1): (4.0, 'test')})
    if any('lane 7' in e and 'seq 2 stand' in e for e in errs) or any('seq 1 walk' in e and '101' in e for e in errs):
        problems.append(f'a waiver at or under its floor did not hold: {errs}')
    errs = run(steps, units, waive={(0, 2, 'lane', 7): (11.0, 'test')})
    if not any('seq 2 stand' in e and 'lane 7' in e for e in errs):
        problems.append('a waiver whose floor is over the distance still hid the finding')
    # the walk INTO a plain pull is a walk past everything on the way, bar the pull's own pack (pack 4 at the end of the line)
    sp2 = spawns + [dict(guid=4, entry=104, x=0.0, y=-60.0, z=0.0, move=0, path=0)]
    steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('pull', 0.0, -60.0)}
    errs = PC.clearance_errors(steps, [unit(1, 0, 104, 0.0, -60.0)], 0, spawn_data=(sp2, paths))
    if not any('seq 1 walk into the pull' in e and 'living 101 1 ' in e for e in errs) or any('104 4' in e for e in errs):
        problems.append(f'the walk into a plain pull was not sampled (or held to its own pack): {errs}')
    # no look-ahead: a walk may not pass a pack because the plan pulls it 59 rows later (TBF #1012 review: the hall exit walked within 10 yd of
    # a formation pulled 59 steps on); only the pull a walk directly approaches is left out of it
    steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('move', 9.0, 0.0)}
    for i in range(2, 60):
        steps[(0, i)] = row('move', 0.0, 60.0 + i % 2)
    steps[(0, 60)] = row('pull', 0.0, 0.0)
    errs = run(steps, [unit(60, 0, 101, 0.0, 0.0)])
    if not any('seq 1 walk' in e and 'living 101 1 ' in e for e in errs):
        problems.append(f'a walk past a pack pulled 59 rows later was not found: {errs}')
    # distances are 3D: a pack 14 yd off on the map and 7 yd above is 15.7 yd away, a pack 14 yd off and 3 yd above 14.3 yd
    for dz, want in ((7.0, False), (3.0, True)):
        sp3 = [dict(guid=5, entry=105, x=14.0, y=0.0, z=dz, move=0, path=0)]
        steps = {(0, 0): row('move', 0.0, 60.0), (0, 1): row('move', 0.0, 0.0)}
        errs = PC.clearance_errors(steps, [], 0, spawn_data=(sp3, {}))
        if any('105 5' in e for e in errs) != want:
            problems.append(f'a pack {dz} yd above and 14 yd off a walk: finding is {not want}, wanted {want}')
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
    problems = test_zulfarrak_stairs_fix()
    print('zulfarrak stairs fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_zulfarrak_stairs_event()
    print('zulfarrak stairs event:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_plan_migration_strings_fit_their_columns()
    print('plan migration strings fit their columns:', 'PASS' if not problems else 'FAIL')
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
    problems = test_plan_clearance_helper()
    print('plan clearance helper:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_stratholme_live_pulls_fix()
    print('stratholme_live pulls fix:', 'PASS' if not problems else 'FAIL')
    for problem in problems[:20]:
        print('   ', problem)
    bad += bool(problems)
    print('PASS' if not bad else f'FAIL ({bad} plans/checks)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
