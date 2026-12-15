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
    # Krol'dok plan round (2026-12-13): the Forever-only 5-man on map 3039.
    'kroldok_stronghold': 3039,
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
    if plan['plan'] == 'kroldok_stronghold':
        # The map 3039 mesh check (plan-check --forever on the map's tiles, 12-13): a pull group the plan gives no
        # approach point is fought from a stand the run computes itself, and nine of those stands land off the map's
        # floor (under it or under the storey above): the run's walk answers partial and stops there. Each move row
        # below is the floor point the party's walk completes, 12-30 yd from its own pack (nearest member; the pack
        # is spread, so a member distance is the tank's shot) and at least 25 yd from every pack not cleared yet.
        # Checked on the map's own tiles: 67 walk hops planned, 0 the walk cannot complete.
        approaches = {
            (0, 4): (-7526.7056, -3746.284, 143.957),
            (0, 12): (-7488.0, -3851.2, 137.6703),
            (2, 4): (-7312.2866, -3995.009, 264.4987),
            (2, 11): (-7309.4712, -4232.6313, 250.0395),
            (3, 3): (-7364.0801, -4408.8315, 167.8212),
            (4, 1): (-7145.6885, -4437.4478, 183.7317),
            (4, 3): (-7200.2437, -4395.4048, 242.1005),
            (4, 7): (-7227.7583, -4301.4053, 188.9617),
            (4, 8): (-7102.9189, -4269.1616, 207.9686),
        }
        pulls = {}
        for t in steps.values():
            if t['kind'] != 'pull':
                continue
            m = re.match(r'pull group (\d+)(;|$)', str(t['comment']))
            if m:
                pulls[(t['leg'], int(m.group(1)))] = t
        for key, pt in approaches.items():
            leg, n = key
            pull = pulls.get(key)
            if pull is None:
                errs.append(f'kroldok_stronghold: leg {leg} pull group {n} is gone')
                continue
            stand = steps.get((leg, pull['seq'] - 1))
            if stand is None or stand['kind'] != 'move':
                errs.append(f'kroldok_stronghold: leg {leg} pull group {n} has no approach move right before it')
                continue
            have = (float(stand['x']), float(stand['y']), float(stand['z']))
            if any(abs(a - b) > 0.01 for a, b in zip(have, pt)):
                errs.append(f'kroldok_stronghold: leg {leg} pull group {n} approach is not the mesh-checked point '
                            f'{pt[0]:.4f} {pt[1]:.4f} {pt[2]:.4f}')
            own = [(float(u['x']), float(u['y']), float(u['z'])) for u in units
                   if (u['leg'], u['seq']) == (leg, pull['seq'])]
            later = [(float(u['x']), float(u['y']), float(u['z'])) for u in units
                     if (u['leg'], u['seq']) > (leg, pull['seq'])]
            if not own:
                errs.append(f'kroldok_stronghold: leg {leg} pull group {n} has no pack unit rows')
            else:
                near = min(math.dist(pt, q) for q in own)
                if not 12.0 <= near <= 30.0:
                    errs.append(f'kroldok_stronghold: leg {leg} pull group {n} approach stands {near:.1f} yd from '
                                f'its pack (12-30 yd: outside the pack, in the tank\'s shot)')
            if later and min(math.dist(pt, q) for q in later) < 25.0:
                errs.append(f'kroldok_stronghold: leg {leg} pull group {n} approach stands within 25 yd of a pack '
                            f'not cleared yet')
            errs.extend(f'kroldok_stronghold: clearance: {e}' for e in PC.clearance_errors(
                steps, units, int(plan['map']), scope=PC.scope_rows((leg, pull['seq'] - 1, pull['seq']))))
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
    if plan['plan'] == 'kroldok_stronghold':
        # The map 3039 mesh check (plan-check --forever on the map's tiles, 12-13): leg 0 pull group 4 (the 258042
        # pack) is the group the plan gives no approach point, and the stand the run derives for it
        # (-7532.1 -3747.0 142.0) stands 2.6 yd under the map's floor. Its floor is cut off from the party's spot by a
        # mesh gap, so the run's walk answers partial and stops. The move row before the pull is the nearest floor
        # point the walk completes from where the party stands (5.5 yd out); it stays in the tank's shot of the pack
        # and clear of every pack not cleared yet.
        pull = next((t for t in steps.values() if t['leg'] == 0 and t['kind'] == 'pull'
                     and str(t['comment']) == 'pull group 4'), None)
        stand = steps.get((0, pull['seq'] - 1)) if pull else None
        if pull is None:
            errs.append('kroldok_stronghold: leg 0 pull group 4 is gone')
        elif stand is None or stand['kind'] != 'move':
            errs.append('kroldok_stronghold: leg 0 pull group 4 has no approach move right before it')
        else:
            pt = (float(stand['x']), float(stand['y']), float(stand['z']))
            if not (abs(pt[0] + 7526.7056) < 0.01 and abs(pt[1] + 3746.284) < 0.01 and abs(pt[2] - 143.957) < 0.01):
                errs.append('kroldok_stronghold: the pull group 4 approach is not the mesh-checked point '
                            '-7526.7056 -3746.284 143.957')
            own = [(float(u['x']), float(u['y']), float(u['z'])) for u in units
                   if (u['leg'], u['seq']) == (0, pull['seq'])]
            later = [(float(u['x']), float(u['y']), float(u['z'])) for u in units
                     if (u['leg'], u['seq']) > (0, pull['seq'])]
            if not own:
                errs.append('kroldok_stronghold: leg 0 pull group 4 has no pack unit rows')
            else:
                near = min(math.dist(pt, q) for q in own)
                if not 15.0 <= near <= 30.0:
                    errs.append('kroldok_stronghold: the pull group 4 approach stands %.1f yd from its pack '
                                '(15-30 yd: the tank\'s shot)' % near)
            if later and min(math.dist(pt, q) for q in later) < 25.0:
                errs.append('kroldok_stronghold: the pull group 4 approach stands within 25 yd of a pack not '
                            'cleared yet')
            errs.extend('kroldok_stronghold: clearance: %s' % e for e in PC.clearance_errors(
                steps, units, int(plan['map']), scope=PC.scope_rows((0, pull['seq'] - 1, pull['seq']))))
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
            plan_val = leg = leg_in = seq = seq_in = kind = entries = None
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
                elif (mc := re.fullmatch(r"`?entries`?\s*=\s*'([^']*)'", clause, re.I)):
                    entries = mc.group(1)
                elif (mc := re.fullmatch(r"ABS\(\s*`?(\w+)`?\s*-\s*\(?\s*([-\d.]+)\s*\)?\s*\)\s*<\s*([-\d.]+)", clause, re.I)):
                    abs_guards.append((mc.group(1), float(mc.group(2)), float(mc.group(3))))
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
                if entries is not None and str(row['entries']) != entries:
                    return False
                if any(abs(float(row[ac]) - av) >= atol for ac, av, atol in abs_guards):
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
LARVA_WAIT_LAPS = 3       # the larva's wait outlasts three laps: at its timeout with the larva alive the run pauses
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


DME_LIVE_FIX = '2026_12_06_00_tortoisebots_plan_dire_maul_east_live_fix.sql'
DME_CAMP_FIX = '2026_12_06_01_tortoisebots_plan_dire_maul_east_camp_fix.sql'
DME_LIVE_GROUPS_FIX = '2026_12_08_01_tortoisebots_plan_dire_maul_east_live_groups.sql'
DME_STAND_FIX = '2026_12_10_03_tortoisebots_plan_dire_maul_east_stand_54.sql'
DME_LASHER_IRONBARK_FIX = '2026_12_10_37_tortoisebots_plan_dire_maul_east_lasher_ironbark.sql'
DME_STAND_46_29_FIX = '2026_12_10_41_tortoisebots_plan_dire_maul_east_stand_46_29.sql'
DME_WHIPS_FIRST_FIX = '2026_12_10_48_tortoisebots_plan_dire_maul_east_whips_first_ironbark_floor.sql'
DME_WHIP_STANDS_FIX = '2026_12_10_53_tortoisebots_plan_dire_maul_east_whip_stands_stalker_stand.sql'
DME_GROUP47_FIX = '2026_12_11_52_tortoisebots_plan_dire_maul_east_group47_stand_group26_in_shot.sql'
DME_GROUP28_FIX = '2026_12_11_65_tortoisebots_plan_dire_maul_east_group28_stand_off_satyrs.sql'
DME_STALKER_FIX = '2026_12_11_70_tortoisebots_plan_dire_maul_east_stalker_ambush_off_group26.sql'
DME_GROUP46_FIX = '2026_12_13_13_tortoisebots_plan_dire_maul_east_group46_stand_lasher_reach.sql'
# The tank's shot on the live box is 28.5 yd less a margin: a pull's nearest unit is inside this.
DME_IN_SHOT_NEAREST_YD = 26.0
DME_DOOR_POINT = (131.286, -278.89)       # object 176907, the door the leg 3 wait_object reads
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
# The camp 4290351/52/62 (camp B) stands 15.7 yd from the lane's in-shot stretch of the phase lasher + formation pull (0, 55)
# from -60 -380: 28 yd from the tank and 17 yd from loop node 8, where the formation is pulled; it is pulled next from the same stand.
DME_IN_SHOT_WAIVER = {((0, 25), 20300907), ((0, 55), 4290351), ((0, 55), 4290352), ((0, 55), 4290362)}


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
    round2 = name in (DME_CAMP_FIX, DME_LIVE_GROUPS_FIX)  # issue #931; #960 keeps the same rows: the treants are pulled with the tangler, kill_first opens 11462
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


DME_STAND_EVIDENCE_YD = 1.0   # the stand is on a point the plan or a spawn proves
DME_STAND_STOREY_YD = 3.0     # the lower floor lies 20+ yd below the upper one: only its own storey can reach the stand


def _dme_stand_54_errors(steps, units, spawns):
    """Run steps 54 and 56 of dire_maul_east stand on upper-floor ground and 22+ yd from every pack still alive.

    dme-1731 (2026-12-09): both stood at -60 -380, which has no z -4 spawn within 15 yd (spawns-map429.tsv holds the
    upper floor's lane y -345..-365 and the satyr row y -395..-405; the lower floor lies under the point), and the lead's
    walk there turned back west on partial routes (two stall:partial pauses) to the opening stand. Each stand now sits
    within 1 yd in 2D and in height of an upper-floor static spawn or of a point another plan row walks, 22+ yd from every
    pack unit still alive when the party stands there (plan order: a pack pulled by an earlier row is dead; the lower
    floor is another storey), and inside the 33 yd ranged shot of the pack its stand pull serves."""
    errors = []
    static = [s for s in spawns if not s['path'] and abs(s['z'] + 4.05) <= 2.0]
    moved = {(0, 54), (0, 56)}
    walks = [(k, float(s['x']), float(s['y']), float(s['z'])) for k, s in steps.items()
             if s['kind'] == 'move' and k not in moved]
    for seq in (54, 56):
        key = (0, seq)
        row = steps.get(key)
        if row is None or row['kind'] != 'move' or not str(row['comment']).startswith('pull stand'):
            errors.append(f'dire_maul_east {key} is not a pull stand row')
            continue
        at = (float(row['x']), float(row['y']), float(row['z']))
        evidence = [f'spawn {s["guid"]}' for s in static
                    if math.hypot(s['x'] - at[0], s['y'] - at[1]) <= DME_STAND_EVIDENCE_YD
                    and abs(s['z'] - at[2]) <= DME_STAND_EVIDENCE_YD]
        evidence += [f'row {k[0]}:{k[1]}' for k, x, y, z in walks
                     if math.hypot(x - at[0], y - at[1]) <= DME_STAND_EVIDENCE_YD
                     and abs(z - at[2]) <= DME_STAND_EVIDENCE_YD]
        if not evidence:
            errors.append(f'dire_maul_east {key} stand {at[0]:.3f} {at[1]:.3f} {at[2]:.3f} is within 1 yd of no upper-floor '
                          f'spawn and no other plan row point: it is off the upper floor mesh')
        alive = [(math.hypot(float(u['x']) - at[0], float(u['y']) - at[1]), u) for u in units
                 if (int(u['leg']), int(u['seq'])) >= key and abs(float(u['z']) - at[2]) <= DME_STAND_STOREY_YD]
        alive.sort(key=lambda pair: pair[0])
        for d, u in alive:
            if d < DME_AGGRO_YD:
                errors.append(f'dire_maul_east {key} stand: {u["entry"]} of {u["leg"]}:{u["seq"]} is {d:.1f} yd away '
                              f'(a living pack, min {DME_AGGRO_YD:.0f})')
        pull = steps.get((0, seq + 1))
        if pull is None or pull['kind'] != 'pull':
            errors.append(f'dire_maul_east {key}: no pull row serves its stand')
            continue
        to_centre = math.hypot(float(pull['x']) - at[0], float(pull['y']) - at[1])
        if to_centre > DME_SHOT_YD:
            errors.append(f'dire_maul_east {key}: its pull centre is {to_centre:.1f} yd away (want <= {DME_SHOT_YD:.0f}: the shot)')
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


# Issue #960: the live-only Dire Maul East creatures of the 2026-12-06 world DB (spawns-map429.tsv, guid < 20000000).
# Every one within 20 yd of a plan stand (the move row before a pull) or pull point must be owned by a pull row, and so
# must every member of its social group (same entry, 10 yd). Ownership is a unit row of that entry on a pull step, on the
# spawn to 0.001 yd. The groups this migration adds: 52 camp 4290353/54/63, 53 phase lasher 4290846 (with its tangler
# formation), 54 camp 4290351/52/62, 55 whip lashers 4290610/11/12; groups 19, 40, 26, 28 and 49 take their live members
# (the satyrs 4290263/271 join the group 28 camp, 4290262/269 the group 49 camp: each stands within 15 yd of it).
DME_LIVE_GROUP_OWNER = {
    4290353: '52', 4290354: '52', 4290363: '52',
    4290846: '53',
    4290351: '54', 4290352: '54', 4290362: '54',
    4290610: '55', 4290611: '55', 4290612: '55',
    4290262: '49', 4290269: '49',
    4290263: '28', 4290271: '28',
    4290613: '19', 4290615: '19', 4290617: '19', 4290618: '19', 4290619: '19',
    4290254: '40',
    4290266: '26', 4290273: '26',
}


def dme_live_group_owner_errors(T, spawns):
    """Issue #960's rule: every live-only spawn of map 429 within 20 yd of a pull point or its stand is owned by a pull row,
    and a social group is flagged as a whole. Returns (errors, flagged guids, {guid: (nearest yd, point key, kind, comment)})."""
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T.get('ai_dungeon_step_unit', (None, []))[1]
    live = [s for s in spawns if int(s['guid']) < 20000000]

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def key_of(r):
        return (int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3))

    points = []
    pull_keys = {k for k, s in steps.items() if s['kind'] == 'pull'}
    for k in sorted(pull_keys):
        row = steps[k]
        points.append((k, 'pull', pos(row), str(row['comment'])))
        prev = steps.get((k[0], k[1] - 1))
        if prev is not None and prev['kind'] == 'move':
            points.append((k, 'stand', pos(prev), str(prev['comment'])))
    near = {}
    for s in live:
        d, k, kind, comment = min(((math.dist(pos(s), p[2]), p[0], p[1], p[3]) for p in points),
                                  key=lambda t: t[0])
        if d <= 20.0:
            near[s['guid']] = (d, k, kind, comment)
    # A social group: same entry, 10 yd apart (the live camps stand on one point; the whip lashers 3-6 yd).
    parent = {s['guid']: s['guid'] for s in live}

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    for i, a in enumerate(live):
        for b in live[i + 1:]:
            if int(a['entry']) == int(b['entry']) and math.dist(pos(a), pos(b)) <= 10.0:
                ra, rb = find(a['guid']), find(b['guid'])
                if ra != rb:
                    parent[rb] = ra
    comps = {}
    for s in live:
        comps.setdefault(find(s['guid']), []).append(s['guid'])
    flagged = set(near)
    for comp in comps.values():
        if flagged.intersection(comp):
            flagged.update(comp)
    have, need = {}, {}
    for s in live:
        need[key_of(s)] = need.get(key_of(s), 0) + 1
    for u in units:
        if (int(u['leg']), int(u['seq'])) in pull_keys:
            k = key_of(u)
            have[k] = have.get(k, 0) + 1
    errors = []
    for s in live:
        if s['guid'] not in flagged:
            continue
        k = key_of(s)
        if have.get(k, 0) >= need[k]:
            continue
        own = near.get(s['guid'])
        if own is None:
            where = ('a member of its social group stands within 20 yd of a plan stand or pull point, and the group'
                     ' has no pull row')
        else:
            where = f'the nearest plan point is {own[1]} {own[2]} ({own[3]}) {own[0]:.1f} yd off'
        errors.append(f'live-only {s["entry"]} guid {s["guid"]} at {s["x"]:.1f} {s["y"]:.1f} {s["z"]:.1f}: {where}; '
                      f'{have.get(k, 0)} pull unit row(s) on its spawn, want {need[k]}')
    return errors, flagged, near


def test_dire_maul_east_live_groups():
    """TBF #960: the live-only Dire Maul East camps that stood near the plan's stands and pulls are pulled.

    spawns-map429.tsv carries the live-only spawns of the 2026-12-06 world DB (guid < 20000000). The 12-06 camp-fix plan
    owned none of these: camp 4290353/54/63 stood 5.6 yd from the -100 -352 stand, camp 4290351/52/62 13.6 yd from pull
    group 15, phase lasher 4290846 8.9 yd from the -55 -350 stand, the whip lashers 4290610-12 on the walk east, the
    satyr 4290254 12.4 yd from group 40, and the lower-floor satyrs around the leg 1 camps. The 12-08 migration adds
    stand pulls 52-55, merges the satyrs 4290263/271 into group 28 and 4290262/269 into group 49, pulls the phase lasher with its tangler
    formation (group 53) and puts the live members on groups 19, 40, 26 and 28."""
    path = os.path.join(ROOT, 'sql', 'world', DME_LIVE_GROUPS_FIX)
    if not os.path.exists(path):
        return [f'{DME_LIVE_GROUPS_FIX} is gone']
    errors = test_dire_maul_east_live_fix(DME_LIVE_GROUPS_FIX)
    T = read_plan(path)
    steps = {(int(s['leg']), int(s['seq'])): s for s in T['ai_dungeon_step'][1]}
    units = T['ai_dungeon_step_unit'][1]
    by_step = {}
    for u in units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    if len(steps) != 374:
        errors.append(f'{DME_LIVE_GROUPS_FIX} has {len(steps)} step rows, want 374')
    if len(units) != 304:
        errors.append(f'{DME_LIVE_GROUPS_FIX} has {len(units)} unit rows, want 304')
    if sum(1 for s in steps.values() if s['kind'] == 'pull') != 94:
        errors.append(f'{DME_LIVE_GROUPS_FIX} has {sum(1 for s in steps.values() if s["kind"] == "pull")} pull rows, want 94')
    spawns, paths_429 = P.read_spawns(429)
    errors += dme_stand_pull_distances(steps, by_step, units, spawns, paths_429)
    errors += dme_named_guids_exist(path, T, spawns, paths_429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    # The rule on this plan and, as a guard against a vacuous rule, on the camp-fix plan it replaces.
    owner_errors, flagged, _ = dme_live_group_owner_errors(T, spawns)
    errors += owner_errors
    old = read_plan(os.path.join(ROOT, 'sql', 'world', DME_CAMP_FIX))
    old_errors, _, _ = dme_live_group_owner_errors(old, spawns)
    for guid in (4290353, 4290351, 4290846, 4290254, 4290262, 4290263):
        if not any(str(guid) in e for e in old_errors):
            errors.append(f'the live-group rule does not flag guid {guid} on {DME_CAMP_FIX}: it cannot catch this issue')

    # Every live group this issue names is owned by the row the header says, through a unit row on its spawn.
    by_guid = {s['guid']: s for s in spawns}
    live_keys = {}
    for s in spawns:
        if int(s['guid']) < 20000000:
            live_keys.setdefault((int(s['entry']), round(float(s['x']), 3), round(float(s['y']), 3),
                                  round(float(s['z']), 3)), []).append(s['guid'])
    owners = {}
    for u in units:
        k = (int(u['leg']), int(u['seq']))
        if k not in steps or steps[k]['kind'] != 'pull':
            continue
        for guid in live_keys.get((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                                   round(float(u['z']), 3)), ()):
            owners.setdefault(guid, set()).add(str(steps[k]['comment']))
    for guid, group in DME_LIVE_GROUP_OWNER.items():
        if guid not in by_guid:
            errors.append(f'live-only guid {guid} is not in spawns-map429.tsv')
            continue
        if not any(re.search(rf'pull group {group}\b', c) for c in owners.get(guid, ())):
            errors.append(f'live-only guid {guid} ({by_guid[guid]["entry"]}) is not owned by pull group {group}: '
                          f'{sorted(owners.get(guid, ()))}')

    # The stand pulls: flag 8192, a pull-stand move right before, own units inside the radius and 19-45 yd off. Group 53's
    # tangler formation stands on its own spawn (its loop passes the centre), like the opening's 803009440 pull.
    for group in (52, 53, 54, 55, 28):
        rows = [(k, s) for k, s in steps.items() if s['kind'] == 'pull' and (group != 28 or k[0] == 1)
                and re.match(rf'pull group {group}\b', str(s['comment']))]
        if len(rows) != 1:
            errors.append(f'pull group {group}: {len(rows)} rows, not one')
            continue
        k, pull = rows[0]
        if int(pull['flags']) & 8192 == 0:
            errors.append(f'pull group {group} is not a stand pull (flag 8192)')
        stand = steps.get((k[0], k[1] - 1))
        if stand is None or stand['kind'] != 'move' or str(stand['comment']) != 'pull stand':
            errors.append(f'pull group {group} has no pull stand right before it')
            continue
        own = by_step.get(k, [])
        if not own:
            errors.append(f'pull group {group} has no unit rows')
            continue
        if group == 53:
            if sorted(int(u['entry']) for u in own) != [11462, 11462, 11464, 13196]:
                errors.append('pull group 53 does not own the phase lasher and the tangler formation (13196, 11464, 11462 x2)')
            own = [u for u in own if int(u['entry']) == 13196]
        nearest = min(math.dist(pos(stand), pos(u)) for u in own)
        if not 19.0 <= nearest <= 45.0:
            errors.append(f'pull group {group}: the stand is {nearest:.1f} yd from its nearest unit (want 19-45)')
        for u in own:
            if math.dist(pos(pull), pos(u)) > float(pull['radius']):
                errors.append(f'pull group {group}: unit {u["entry"]} stands outside the pull radius')
    # The three expanded rows take every live member, and their radius covers it.
    for leg, comment, radius, entries in ((0, 'pull group 19', 24.0, [13022] * 12),
                                          (0, 'pull group 40', 13.0, [11457, 13276, 11451, 11451]),
                                          (1, 'pull group 26', 14.3, [11452, 11453, 11452, 11453, 11452, 11453]),
                                          (1, 'pull group 28', 12.5, [11452, 11453, 13276, 11457, 11452, 11453]),
                                          (0, 'pull group 49', 10.0, [11454, 11455, 11456, 11452, 11453])):
        row = next((s for k, s in steps.items() if k[0] == leg
                    and (str(s['comment']).startswith(comment + ';') or str(s['comment']) == comment)), None)
        if row is None:
            errors.append(f'leg {leg} {comment} is gone')
            continue
        if float(row['radius']) + 0.001 < radius:
            errors.append(f'{comment} radius is {row["radius"]}, want at least {radius}')
        k = (int(row['leg']), int(row['seq']))
        got = sorted(int(u['entry']) for u in by_step.get(k, []))
        if got != sorted(entries):
            errors.append(f'{comment} owns {got}, want {sorted(entries)}')
    # The stand fix of the dme-1731 run (2026-12-09): rows 54 and 56 move onto the upper floor. The rule also runs on the
    # plan without the fix, where it must flag both old -60 -380 points: otherwise it cannot catch this issue.
    final_steps, final_units = final_plan('dire_maul_east', skip=('whips_first_ironbark_floor',
                                                                   'whip_stands_stalker_stand',
                                                                   'group47_stand_group26_in_shot',
                                                                   'group46_stand_lasher_reach'))
    errors += _dme_stand_54_errors(final_steps, final_units, spawns)
    unfixed = _dme_stand_54_errors(*final_plan('dire_maul_east', skip=(DME_STAND_FIX, 'whips_first_ironbark_floor', 'whip_stands_stalker_stand',
                                                             'group47_stand_group26_in_shot',
                                                             'group46_stand_lasher_reach')), spawns)
    if sum('no upper-floor spawn' in e for e in unfixed) != 2:
        errors.append('the stand rule does not flag both -60 -380 stands on the plan without its fix: it cannot catch this issue')
    return errors


def test_dire_maul_east_lasher_ironbark():
    """dme-full2-2301 (the 2026-12-09 level-58 run): the phase lasher 13196 as a stand pull and the Ironbark gossip where
    the party can walk to it.

    The run wiped three times at step 3: the phase lasher was a plain pull whose walk line passes 6 yd from the tangler
    loop 803009440 and ~13 yd from the stomper loop 803009470, so both loops joined. It is a stand pull (flag 8192,
    clearance 60 as the stomper's seq 8) from the seq 2 stand -176 -337 now, 28.7 yd from the tangler loop and 27.6 yd
    from the stomper loop. The gossip Redeemed Ironbark 14241 was leg 3 seq 0, 200 yd and 74 yd of height from
    Lethtendris' room ("no walkable path"), though the party stands 43.9 yd from it at leg 1 seq 45 (pull group 9, the
    same floor) after Zevrim dies: it is leg 1 seq 46 now and the later leg 1 rows shift by one. The door 176907 wait
    moves from the top of leg 3 to after the move 106.667 -277.333, 24.7 yd from the door. Every other row is unchanged."""
    path = os.path.join(ROOT, 'sql', 'world', DME_LASHER_IRONBARK_FIX)
    if not os.path.exists(path):
        return [f'{DME_LASHER_IRONBARK_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip=('stand_46_29', 'whips_first_ironbark_floor',
                                                                   'whip_stands_stalker_stand',
                                                                   'group47_stand_group26_in_shot',
                                                                   'group28_stand_off_satyrs',
                                                                   'stalker_ambush_off_group26',
                                                                   'group46_stand_lasher_reach'))
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('lasher_ironbark', 'stand_46_29',
                                                              'whips_first_ironbark_floor', 'whip_stands_stalker_stand',
                                                              'group47_stand_group26_in_shot',
                                                              'group28_stand_off_satyrs',
                                                              'stalker_ambush_off_group26',
                                                              'group46_stand_lasher_reach'))
    spawns, paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    by_step = {}
    for u in final_units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)

    # 1. the phase lasher is a stand pull from the opening stand, and that stand keeps every live lane 22+ yd off.
    lasher = final_steps.get((0, 3))
    if lasher is None or lasher['kind'] != 'pull' or int(lasher['flags']) & 8192 == 0:
        errors.append('leg 0 seq 3 is not a stand pull (flag 8192)')
    elif int(lasher['param']) != 60:
        errors.append(f"leg 0 seq 3 has clearance param {lasher['param']}, not 60")
    stand = final_steps.get((0, 2))
    if (stand is None or stand['kind'] != 'move'
            or math.hypot(float(stand['x']) + 176.0, float(stand['y']) + 337.0) > 0.01):
        errors.append('the move row right before leg 0 seq 3 is not the -176 -337 stand')
    errors += [e for e in dme_stand_pull_distances(final_steps, by_step, final_units, spawns, paths_429) if '(0, 3)' in e]

    # 2. the gossip is leg 1 seq 46, right after pull group 9 (all 13022 on the z -57 floor), after Zevrim.
    gossips = [(k, s) for k, s in final_steps.items() if s['kind'] == 'gossip']
    if len(gossips) != 1:
        errors.append(f'the plan has {len(gossips)} gossip rows, not one')
    else:
        key, row = gossips[0]
        if key != (1, 46) or int(row['entry']) != 14241:
            errors.append(f'the gossip 14241 is leg {key[0]} seq {key[1]}, not leg 1 seq 46')
        group9 = final_steps.get((1, 45))
        own = by_step.get((1, 45), [])
        if group9 is None or group9['kind'] != 'pull' or not own:
            errors.append('leg 1 seq 45 is not the pull group 9 row the gossip follows')
        elif (sorted({int(u['entry']) for u in own}) != [13022]
              or any(abs(float(u['z']) + 57.0) > 1.5 for u in own)):
            errors.append('the row before the gossip does not pull pull group 9 (all 13022 on the z -57 floor)')
        else:
            flat = math.dist(pos(row)[:2], pos(group9)[:2])
            dz = abs(pos(row)[2] - pos(group9)[2])
            if flat > 50.0 or dz > 5.0:
                errors.append(f'the gossip is {flat:.1f} yd and {dz:.1f} yd in height from pull group 9 (want <= 50 / 5)')
        zevrim = [k for k, s in final_steps.items() if s['kind'] == 'boss' and int(s['entry']) == 11490]
        if len(zevrim) != 1 or not zevrim[0] < key:
            errors.append('the gossip does not run after the Zevrim 11490 boss row')

    # 3. the door wait is in leg 3, after a move within 40 yd of the door and before the first row within 10 yd of it.
    waits = [(k, s) for k, s in final_steps.items() if s['kind'] == 'wait_object' and int(s['entry']) == 176907]
    if len(waits) != 1:
        errors.append(f'the plan has {len(waits)} door 176907 waits, not one')
    else:
        key, _row = waits[0]
        if key[0] != 3:
            errors.append(f'the door 176907 wait is in leg {key[0]}, not leg 3')
        before = final_steps.get((key[0], key[1] - 1))
        if before is None or before['kind'] != 'move' or math.dist(pos(before)[:2], DME_DOOR_POINT) > 40.0:
            errors.append('the move right before the door wait is not within 40 yd of 131.286 -278.89')
        near = sorted(k[1] for k, s in final_steps.items()
                      if k[0] == key[0] and k != key and math.dist(pos(s)[:2], DME_DOOR_POINT) <= 10.0)
        if not near or near[0] < key[1]:
            errors.append(f'the door wait is not before the first row within 10 yd of the door ({near[:1]})')
        alzzin = [k for k, s in final_steps.items() if s['kind'] == 'boss' and int(s['entry']) == 11492]
        if len(alzzin) != 1 or not key < alzzin[0]:
            errors.append('the door wait does not run before the Alzzin 11492 boss row')

    # 4. every other step and unit row is the plan before this migration, seq renumbered 0..n-1 in order.
    def strip(row):
        return {c: str(row[c]) for c in row if c != 'seq'}

    cur_by_leg, final_by_leg = {}, {}
    for key, s in sorted(cur_steps.items()):
        cur_by_leg.setdefault(key[0], []).append(s)
    for key, s in sorted(final_steps.items()):
        final_by_leg.setdefault(key[0], []).append(s)
    gossip_cur = dict(cur_steps[(3, 0)])
    gossip_cur['leg'] = 1
    wait_cur = cur_steps[(3, 1)]
    expected = {
        1: [strip(s) for s in cur_by_leg[1][:46]] + [strip(gossip_cur)] + [strip(s) for s in cur_by_leg[1][46:]],
        3: ([strip(s) for s in cur_by_leg[3][2:47]] + [strip(wait_cur)]
            + [strip(s) for s in cur_by_leg[3][47:]]),
    }
    for leg, want in expected.items():
        got = [strip(s) for s in final_by_leg[leg]]
        if len(got) != len(want):
            errors.append(f'leg {leg} has {len(got)} rows, not {len(want)}')
        elif got != want:
            i = next(i for i, (a, b) in enumerate(zip(got, want)) if a != b)
            errors.append(f'leg {leg} seq {i} is not the row the plan held before this migration: {got[i]} vs {want[i]}')
    for leg in (0, 2):
        for i, (got, was) in enumerate(zip([strip(s) for s in final_by_leg[leg]], [strip(s) for s in cur_by_leg[leg]])):
            if got == was or (leg == 0 and i == 3):
                continue
            errors.append(f'leg {leg} seq {i} changed, and only leg 0 seq 3, leg 1 and leg 3 may')
            break
    # leg 0 seq 3 changes flags, param and comment only (the stand pull); its unit row stays on the spawn.
    cur_lasher, final_lasher = cur_steps[(0, 3)], final_steps.get((0, 3))
    if final_lasher is not None:
        changed = {c for c in cur_lasher if str(final_lasher.get(c)) != str(cur_lasher[c])}
        if changed - {'flags', 'param', 'comment'}:
            errors.append(f'leg 0 seq 3 changes {sorted(changed)}, not only its flags, param and comment')
        if [strip(u) for u in by_step.get((0, 3), [])] != \
                [strip(u) for u in cur_units if (int(u['leg']), int(u['seq'])) == (0, 3)]:
            errors.append('the unit row of leg 0 seq 3 is not the one the plan held before this migration')

    def renumber(leg, seq):
        if leg == 1:
            return (1, seq if seq <= 45 else seq + 1)
        return (3, seq - 2 if seq <= 46 else seq - 1)

    want_units = {}
    for u in cur_units:
        leg, seq = int(u['leg']), int(u['seq'])
        if leg == 3 and seq < 2:
            errors.append(f'the plan before this migration has a unit row at leg 3 seq {seq}: the gossip and the wait own none')
            continue
        new = renumber(leg, seq) if leg in (1, 3) else (leg, seq)
        row = {c: str(u[c]) for c in u}
        row['leg'], row['seq'] = str(new[0]), str(new[1])
        want_units[(new[0], new[1], int(u['idx']))] = row
    got_units = {(int(u['leg']), int(u['seq']), int(u['idx'])): {c: str(u[c]) for c in u} for u in final_units}
    if got_units != want_units:
        missing = sorted(set(want_units) - set(got_units))
        extra = sorted(set(got_units) - set(want_units))
        changed = sorted(k for k in set(want_units) & set(got_units) if want_units[k] != got_units[k])
        errors.append(f'the unit rows are not the plan before this migration: {len(missing)} missing, {len(extra)} extra, '
                      f'{len(changed)} changed, first {(missing + extra + changed)[:5]}')

    # 5. the header line states the final plan's counts.
    legs = len({k[0] for k in final_steps})
    want_counts = (legs, len(final_steps), sum(1 for s in final_steps.values() if s['kind'] == 'pull'), len(final_units))
    counts = header_counts(path, 'dire_maul_east')
    if counts != want_counts:
        errors.append(f'the header counts {counts} are not the final plan\'s {want_counts}')

    # 6. a second run writes the same rows.
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


def test_dire_maul_east_stand_46_29():
    """dme-full3-0956 (the 2026-12-10 level-58 run): groups 46 and 29 as stand pulls from a stand of their own.

    Wipe 1 was step 172, the plain pull of group 46 (13196 -36.07 -466.93, 13197 -26.03 -467.01) from where group 45
    died: the tank and the melee walked to -56..-40 -454 and group 47 (11457 + five 13276, the nearest 15.0 yd from
    13197) joined, with a Fel Lash; five died. Group 46 alone was clean at the return. The pull is a stand pull now from
    a new move -60 -455, 46.3 yd from group 47. Wipe 2 was step 213, the plain pull of group 29 (13197 at 0.76 -385.46,
    13.4 yd from group 28's 11453 at -10.348 -393.132): the tank fought it at 0.9..3.0 -390..-398, 9-14 yd from group
    28, and group 28 was on the party after the kill. Its stand is the existing move 25 -400, 36.0 yd from group 28.
    Leg 0 seq 172-193 shift by one; every other row of the plan is unchanged."""
    path = os.path.join(ROOT, 'sql', 'world', DME_STAND_46_29_FIX)
    if not os.path.exists(path):
        return [f'{DME_STAND_46_29_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip=('whips_first_ironbark_floor',
                                                                   'whip_stands_stalker_stand',
                                                                   'group47_stand_group26_in_shot',
                                                                   'group46_stand_lasher_reach'))
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('stand_46_29', 'whips_first_ironbark_floor',
                                                              'whip_stands_stalker_stand',
                                                              'group47_stand_group26_in_shot',
                                                              'group46_stand_lasher_reach'))
    spawns, paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def strip(r):
        return {c: str(r[c]) for c in r}

    by_step = {}
    for u in final_units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)

    # 1. The new stand and the group 46 pull behind it; both stand pulls keep every live pack 22+ yd off.
    stand = final_steps.get((0, 172))
    if stand is None or stand['kind'] != 'move' or math.dist(pos(stand), (-60.0, -455.0, -58.4)) > 0.01:
        errors.append('leg 0 seq 172 is not the new move -60 -455 -58.4')
    elif any(str(stand[c]) != str(cur_steps[(0, 170)][c])
             for c in ('entry', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'door')):
        errors.append('the new move does not keep the zero columns of the seq 170 move it copies')
    pull = final_steps.get((0, 173))
    if pull is None or pull['kind'] != 'pull' or int(pull['flags']) & 8192 == 0 or int(pull['param']) != 0:
        errors.append('leg 0 seq 173 is not the stand pull of group 46 (flag 8192, param 0)')
    group29 = final_steps.get((1, 18))
    if group29 is None or group29['kind'] != 'pull' or int(group29['flags']) & 8192 == 0 or int(group29['param']) != 0:
        errors.append('leg 1 seq 18 is not the stand pull of group 29 (flag 8192, param 0)')
    errors += [e for e in dme_stand_pull_distances(final_steps, by_step, final_units, spawns, paths_429)
               if '(0, 173)' in e or '(1, 18)' in e]

    # 2. Each stand keeps the next pack out of its reach: group 47 46.3 yd, group 28 36.0 yd (2D).
    for stand_key, pack_key, floor in (((0, 172), (0, 175), 40.0), ((1, 17), (1, 20), 30.0)):
        st, pack = final_steps.get(stand_key), by_step.get(pack_key)
        if st is None or not pack:
            errors.append(f'stand {stand_key} or the pack {pack_key} is gone')
            continue
        near = min(math.dist(pos(st)[:2], pos(u)[:2]) for u in pack)
        if near < floor:
            errors.append(f'stand {stand_key} is {near:.1f} yd (2D) from the pack of {pack_key} (want >= {floor:.0f})')

    # 3. Leg 0 seq 173-194 are the plan's seq 172-193 (shifted); every other step and unit row is unchanged.
    if len(final_steps) != len(cur_steps) + 1:
        errors.append(f'the plan has {len(final_steps)} steps, not {len(cur_steps) + 1}')
    for key, row in final_steps.items():
        if key == (0, 172):
            continue   # the new row
        was = cur_steps.get((0, key[1] - 1) if key[0] == 0 and key[1] > 172 else key)
        if was is None:
            errors.append(f'step {key} is new and only leg 0 seq 172 may be')
            continue
        allowed = {'flags', 'param', 'comment'} if key in ((0, 173), (1, 18)) else set()
        diff = {c for c in was if str(row.get(c)) != str(was[c])} - {'seq'}
        if diff - allowed:
            errors.append(f'step {key} changes {sorted(diff - allowed)}, and only the two stand pulls may change')

    want_units = {}
    for u in cur_units:
        leg, seq = int(u['leg']), int(u['seq'])
        nseq = seq + 1 if leg == 0 and seq >= 172 else seq
        row = strip(u)
        row['seq'] = str(nseq)
        want_units[(leg, nseq, int(u['idx']))] = row
    got_units = {(int(u['leg']), int(u['seq']), int(u['idx'])): strip(u) for u in final_units}
    if got_units != want_units:
        missing = sorted(set(want_units) - set(got_units))
        extra = sorted(set(got_units) - set(want_units))
        changed = sorted(k for k in set(want_units) & set(got_units) if want_units[k] != got_units[k])
        errors.append(f'the unit rows are not the plan before this migration: {len(missing)} missing, {len(extra)} extra, '
                      f'{len(changed)} changed, first {(missing + extra + changed)[:5]}')

    # 4. The header states the final plan's counts, and nothing else changed its totals.
    legs = len({k[0] for k in final_steps})
    want_counts = (legs, len(final_steps), sum(1 for s in final_steps.values() if s['kind'] == 'pull'), len(final_units))
    counts = header_counts(path, 'dire_maul_east')
    if counts != want_counts:
        errors.append(f'the header counts {counts} are not the final plan\'s {want_counts}')
    if counts != (4, 375, 94, 304):
        errors.append(f'the final plan is {counts}, not (4, 375, 94, 304)')
    if sum(1 for k in final_steps if k[0] == 0) != 195:
        errors.append(f'leg 0 has {sum(1 for k in final_steps if k[0] == 0)} rows, not 195')

    # 5. A second run writes the same rows, and applied to the plan before it the migration gives the final plan.
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


def test_dire_maul_east_whips_first_ironbark_floor():
    """dme-full4-1721 (the 2026-12-10 level-58 run): the seven whip lashers die before the phase lasher, and the
    Ironbark gossip is walked to from a fixed floor point.

    Step 3 was the phase lasher 13196 stand pull from the seq 2 stand -176 -337, and the fight sat at
    -165 -341..-353, where the seven random-wandering 13022 whip lashers of the plan's seq 4-6 (-133..-143
    -313..-324, 28-35 yd from that stand) joined: one death to a Whip Lasher, then four to the Phase Lasher. The
    three whip lasher parts (3/2/2 bodies) go first now from the same pull centre, the phase lasher stands on the
    seq 2 point again (new seq 6) once they are dead, and every later leg 0 row shifts by one. Step 241 (leg 1 seq
    46) paused on "no walkable path" to Redeemed Ironbark 14241 at -56.59 -269.12 -57.87 after pull group 9, though
    dme-full3 walked in from -66.9 -219.7 through -60.8 -246.6 -57.2: a fixed move row takes that floor point and the
    gossip moves one row down. Every other row and unit row is unchanged but for its seq."""
    path = os.path.join(ROOT, 'sql', 'world', DME_WHIPS_FIRST_FIX)
    if not os.path.exists(path):
        return [f'{DME_WHIPS_FIRST_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip=('whip_stands_stalker_stand',
                                                                  'group47_stand_group26_in_shot',
                                                                  'group46_stand_lasher_reach'))
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('whips_first_ironbark_floor',
                                                              'whip_stands_stalker_stand',
                                                              'group47_stand_group26_in_shot',
                                                              'group46_stand_lasher_reach'))

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def strip(r):
        return {c: str(r[c]) for c in r}

    by_step = {}
    for u in final_units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)

    # 1. The opening order: three whip lasher pulls, the seq 2 stand again, then the phase lasher stand pull.
    kinds = [final_steps.get((0, s), {}).get('kind') for s in range(3, 8)]
    if kinds != ['pull', 'pull', 'pull', 'move', 'pull']:
        errors.append(f'leg 0 seq 3-7 are {kinds}, not the three whip lasher pulls, a move and the phase lasher pull')
    for seq, item, bodies in ((3, 3, 3), (4, 2, 2), (5, 2, 2)):
        row = final_steps.get((0, seq))
        if row is None or row['kind'] != 'pull' or str(row['entries']) != '13022' or int(row['item']) != item:
            errors.append(f'leg 0 seq {seq} is not the 13022 pull of part {seq - 2}/3')
        got = sorted(int(u['entry']) for u in by_step.get((0, seq), []))
        if got != [13022] * bodies:
            errors.append(f'leg 0 seq {seq} owns {got}, not {[13022] * bodies}')
    stand = final_steps.get((0, 6))
    if stand is None or stand['kind'] != 'move' or math.dist(pos(stand), (-176.0, -337.0, -3.0)) > 0.01:
        errors.append('leg 0 seq 6 is not the move -176 -337 -3')
    else:
        if int(stand['flags']) != 0:
            errors.append(f"leg 0 seq 6 has flags {stand['flags']}, not 0")
        if str(stand['comment']) != 'pull stand for the phase lasher: the whip lashers are dead first (dme-full4-1721)':
            errors.append('leg 0 seq 6 does not carry the new stand comment')
        if any(str(stand[c]) != str(cur_steps[(0, 2)][c])
               for c in ('entry', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'door')):
            errors.append('the new stand does not keep the seq 2 move\'s zero columns')
    lasher = final_steps.get((0, 7))
    if (lasher is None or lasher['kind'] != 'pull' or str(lasher['entries']) != '13196'
            or int(lasher['flags']) & 8192 == 0 or int(lasher['param']) != 60):
        errors.append('leg 0 seq 7 is not the 13196 stand pull (flag 8192, param 60)')
    elif str(lasher['comment']) != ('opening: phase lasher 13196, stand pull from the seq 6 stand after the whip lashers '
                                    '(dme-full4-1721)'):
        errors.append('leg 0 seq 7 does not carry the new lasher pull comment')

    # 2. Leg 1: the fixed floor point, then the gossip.
    floor = final_steps.get((1, 46))
    if floor is None or floor['kind'] != 'move' or math.dist(pos(floor), (-60.8, -246.6, -57.2)) > 0.01:
        errors.append('leg 1 seq 46 is not the move -60.8 -246.6 -57.2')
    else:
        if int(floor['flags']) != 0:
            errors.append(f"leg 1 seq 46 has flags {floor['flags']}, not 0")
        if str(floor['comment']) != ('Ironbark approach: a fixed floor point before the gossip (dme-full4-1721; walked '
                                     'in dme-full3-0956)'):
            errors.append('leg 1 seq 46 does not carry the new approach comment')
    gossip = final_steps.get((1, 47))
    if gossip is None or gossip['kind'] != 'gossip' or int(gossip['entry']) != 14241:
        errors.append('leg 1 seq 47 is not the gossip 14241')

    # 3. Every other step is the plan before this migration with its seq shifted; only the lasher pull's comment changes.
    def new_seq(leg, seq):
        if leg == 0:
            if seq <= 2:
                return seq
            if seq == 3:
                return 7
            if seq in (4, 5, 6):
                return seq - 1
            return seq + 1
        if leg == 1 and seq >= 46:
            return seq + 1
        return seq

    want_steps = {(leg, new_seq(leg, seq)): row for (leg, seq), row in cur_steps.items()}
    if len(final_steps) != len(cur_steps) + 2:
        errors.append(f'the plan has {len(final_steps)} steps, not {len(cur_steps) + 2}')
    for key, row in final_steps.items():
        if key in ((0, 6), (1, 46)):
            continue   # the two new moves
        was = want_steps.get(key)
        if was is None:
            errors.append(f'step {key} is new and only (0, 6) and (1, 46) may be')
            continue
        allowed = {'seq', 'comment'} if key == (0, 7) else {'seq'}
        diff = {c for c in set(row) | set(was) if str(row.get(c)) != str(was.get(c))} - allowed
        if diff:
            errors.append(f'step {key} changes {sorted(diff)}, and only the lasher pull may change its comment')

    want_units = {}
    for u in cur_units:
        leg, seq = int(u['leg']), int(u['seq'])
        nseq = new_seq(leg, seq)
        row = strip(u)
        row['seq'] = str(nseq)
        want_units[(leg, nseq, int(u['idx']))] = row
    got_units = {(int(u['leg']), int(u['seq']), int(u['idx'])): strip(u) for u in final_units}
    if got_units != want_units:
        missing = sorted(set(want_units) - set(got_units))
        extra = sorted(set(got_units) - set(want_units))
        changed = sorted(k for k in set(want_units) & set(got_units) if want_units[k] != got_units[k])
        errors.append(f'the unit rows are not the plan before this migration with shifted seqs: {len(missing)} missing, '
                      f'{len(extra)} extra, {len(changed)} changed, first {(missing + extra + changed)[:5]}')

    # 4. The header states the final plan's counts, and no row is lost or gained: 375 steps become 377, pulls and units stay.
    legs = len({k[0] for k in final_steps})
    want_counts = (legs, len(final_steps), sum(1 for s in final_steps.values() if s['kind'] == 'pull'), len(final_units))
    counts = header_counts(path, 'dire_maul_east')
    if counts != want_counts:
        errors.append(f'the header counts {counts} are not the final plan\'s {want_counts}')
    if counts != (4, 377, 94, 304):
        errors.append(f'the final plan is {counts}, not (4, 377, 94, 304)')
    if sum(1 for k in final_steps if k[0] == 0) != 196 or sum(1 for k in final_steps if k[0] == 1) != 79:
        errors.append('leg 0 or leg 1 does not have its 196 or 79 rows')

    # 5. A second run writes the same rows, and applied to the plan before it the migration gives the final plan.
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


def test_dire_maul_east_whip_stands_stalker_stand():
    """dme-seg0-2139 (the 2026-12-10 level-58 run): the three whip lasher parts as stand pulls from the seq 2 stand,
    and group 26 as a stand pull off the Shadowstalker lane.

    Step 3 was the plain pull of whip lasher part 1/3: the tank walked from the -176 -337 stand into the camp at
    -133..-143 -313..-324, which sits on both patrol loops (the stomper 11465, path 803009470, and the tangler
    formation 11464+11462, path 803009440), and the fight drifted north along them into the static phase lasher
    20300935 at -166.727 -271.487 (the plan's 'pull group 0', leg 0 seq 20 then) and group 9: three phase lashers, a
    tangler and a crusher wiped the party. Every whip part is a stand pull from a stand -176 -337 of its own now, so
    the camp is shot from 22+ yd off both loops. Step 220 (leg 1 seq 24) was the plain pull of group 26 (six satyrs
    at -79..-97 -388..-402) from the stand -55 -397.04, which sits on the east end of the Shadowstalker 11456 patrol
    lane 800840360: the patroller joined the six (its victim at -51 -412 and -23.5 -414.8) and the priest, the
    warrior and the mage died. The stand moves 24.9 yd off that lane and 25.9 yd off the Hydrospawn lane 800843820,
    and the pull is a stand pull with clearance 60. Every other step and unit row is unchanged but for its seq (leg 0
    old seq 6+ shift by two)."""
    path = os.path.join(ROOT, 'sql', 'world', DME_WHIP_STANDS_FIX)
    if not os.path.exists(path):
        return [f'{DME_WHIP_STANDS_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip=('group47_stand_group26_in_shot',
                                                                  'group46_stand_lasher_reach'))
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('whip_stands_stalker_stand',
                                                              'group47_stand_group26_in_shot',
                                                              'group46_stand_lasher_reach'))
    spawns, paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def norm(r):
        return {c: round(float(v), 3) if isinstance(v, (int, float)) and not isinstance(v, bool) else str(v)
                for c, v in r.items()}

    by_step, cur_by_step = {}, {}
    for u in final_units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
    for u in cur_units:
        cur_by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)

    # 1. The opening: every whip lasher part is a stand pull from its own stand, then the phase lasher.
    kinds = [final_steps.get((0, s), {}).get('kind') for s in range(2, 10)]
    if kinds != ['move', 'pull', 'move', 'pull', 'move', 'pull', 'move', 'pull']:
        errors.append(f'leg 0 seq 2-9 are {kinds}, not three whip stand pulls between moves and the phase lasher pull')
    comments = {
        3: 'opening: whip lashers 13022 part 1/3 (3 bodies), stand pull from the seq 2 stand: both patrol loops '
           'walk through this camp (dme-seg0-2139)',
        5: 'opening: whip lashers 13022 part 2/3 (2 bodies), stand pull from the seq 4 stand (dme-seg0-2139)',
        7: 'opening: whip lashers 13022 part 3/3 (2 bodies), stand pull from the seq 6 stand (dme-seg0-2139)'}
    for seq, item, bodies in ((3, 3, 3), (5, 2, 2), (7, 2, 2)):
        row = final_steps.get((0, seq))
        if (row is None or row['kind'] != 'pull' or str(row['entries']) != '13022' or int(row['item']) != item
                or int(row['flags']) != 8192 or int(row['param']) != 60):
            errors.append(f'leg 0 seq {seq} is not the 13022 stand pull of part {(seq - 1) // 2}/3 (8192, 60)')
        elif str(row['comment']) != comments[seq]:
            errors.append(f'leg 0 seq {seq} does not carry its stand pull comment')
        got = sorted(int(u['entry']) for u in by_step.get((0, seq), []))
        if got != [13022] * bodies:
            errors.append(f'leg 0 seq {seq} owns {got}, not {[13022] * bodies}')
    def bodies_of(units_at):
        return sorted((int(u['idx']), tuple(sorted((c, v) for c, v in norm(u).items() if c not in ('leg', 'seq'))))
                       for u in units_at)
    for new, old in ((3, 3), (5, 4), (7, 5)):
        if bodies_of(by_step.get((0, new), [])) != bodies_of(cur_by_step.get((0, old), [])):
            errors.append(f'the unit rows of leg 0 seq {new} are not the old seq {old} rows')
    for seq, comment in ((4, 'pull stand for the whip lashers part 2/3 (dme-seg0-2139)'),
                         (6, 'pull stand for the whip lashers part 3/3 (dme-seg0-2139)')):
        row = final_steps.get((0, seq))
        if row is None or row['kind'] != 'move' or math.dist(pos(row), (-176.0, -337.0, -3.0)) > 0.01:
            errors.append(f'leg 0 seq {seq} is not the new move -176 -337 -3')
            continue
        if str(row['comment']) != comment:
            errors.append(f'leg 0 seq {seq} does not carry its stand comment')
        for c in ('entry', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries', 'door'):
            if str(row[c]) != str(cur_steps[(0, 2)][c]):
                errors.append(f"leg 0 seq {seq} does not keep the seq 2 move's zero columns ({c})")
    lasher = final_steps.get((0, 9))
    if (lasher is None or lasher['kind'] != 'pull' or str(lasher['entries']) != '13196'
            or int(lasher['flags']) != 8192 or int(lasher['param']) != 60):
        errors.append('leg 0 seq 9 is not the 13196 stand pull (8192, 60)')

    # 2. Leg 1: the group 26 stand moves off the Shadowstalker and the Hydrospawn lanes, and the pull is a stand pull.
    stand = final_steps.get((1, 23))
    if stand is None or stand['kind'] != 'move' or math.dist(pos(stand), (-32.904, -394.947, -58.614)) > 0.01:
        errors.append('leg 1 seq 23 is not the new move -32.904 -394.947 -58.614')
    else:
        if int(stand['flags']) != 0:
            errors.append(f"leg 1 seq 23 has flags {stand['flags']}, not 0")
        if str(stand['comment']) != ('pull stand for group 26: 24.9 yd from the east end of the Shadowstalker lane '
                                     '800840360, 25.9 yd from the Hydrospawn lane 800843820 (spawn point of 20081632; '
                                     'dme-seg0-2139)'):
            errors.append('leg 1 seq 23 does not carry the new stand comment')
        at = pos(stand)
        for pid in (800840360, 800843820):
            nodes = paths_429[pid]
            near = min(seg_dist(at, nodes[i], nodes[(i + 1) % len(nodes)]) for i in range(len(nodes)))
            if near < DME_AGGRO_YD:
                errors.append(f'leg 1 seq 23 stands {near:.1f} yd from lane {pid} (min {DME_AGGRO_YD:.0f})')
        pull = final_steps.get((1, 24))
        if pull is not None and math.dist(at[:2], (float(pull['x']), float(pull['y']))) > DME_SEEN_YD:
            errors.append("leg 1 seq 23 lies beyond the run's sight of the pull centre")
    pull = final_steps.get((1, 24))
    if (pull is None or pull['kind'] != 'pull' or str(pull['entries']) != '11452,11453'
            or int(pull['flags']) != 8192 or int(pull['param']) != 60):
        errors.append('leg 1 seq 24 is not the group 26 stand pull (8192, 60)')
    else:
        if str(pull['comment']) != ('pull group 26; live 4290266/4290273; stand pull from -32.9 -394.9 with clearance '
                                    '60: the Shadowstalker 11456 patrol walks past this camp (dme-seg0-2139)'):
            errors.append('leg 1 seq 24 does not carry the new pull comment')
        if bodies_of(by_step.get((1, 24), [])) != bodies_of(
                [u for u in cur_units if (int(u['leg']), int(u['seq'])) == (1, 24)]):
            errors.append('leg 1 seq 24 does not keep the old unit rows')

    # 3. The stand rules pass for the three whip stands and the group 26 stand.
    keys = ((0, 3), (0, 5), (0, 7), (1, 24))
    for e in dme_stand_pull_distances(final_steps, by_step, final_units, spawns, paths_429):
        if any(e.startswith(f'stand {key}:') for key in keys):
            errors.append(e)

    # 4. Every other step and unit row is the plan before this migration with its seq moved; nothing else changes.
    def new_seq(leg, seq):
        if leg == 0 and seq == 4:
            return 5
        if leg == 0 and seq >= 5:
            return seq + 2
        return seq

    want_steps = {(leg, new_seq(leg, seq)): row for (leg, seq), row in cur_steps.items()}
    if len(final_steps) != len(cur_steps) + 2:
        errors.append(f'the plan has {len(final_steps)} steps, not {len(cur_steps) + 2}')
    for key, row in final_steps.items():
        if key in ((0, 4), (0, 6)):
            continue   # the two new stands
        was = want_steps.get(key)
        if was is None:
            errors.append(f'step {key} is new and only (0, 4) and (0, 6) may be')
            continue
        allowed = {'seq'}
        if key in ((0, 3), (0, 5), (0, 7)):
            allowed |= {'flags', 'param', 'comment'}
        elif key == (1, 23):
            allowed |= {'x', 'y', 'z', 'comment'}
        elif key == (1, 24):
            allowed |= {'flags', 'param', 'comment'}
        a, b = norm(row), norm(was)
        diff = {c for c in set(a) | set(b) if a.get(c) != b.get(c)} - allowed
        if diff:
            errors.append(f'step {key} changes {sorted(diff)}')
    def unit_body(u):
        d = norm(u)
        d.pop('leg', None)
        d.pop('seq', None)
        return tuple(sorted(d.items()))
    want_units = {(int(u['leg']), new_seq(int(u['leg']), int(u['seq'])), int(u['idx'])): unit_body(u) for u in cur_units}
    got_units = {(int(u['leg']), int(u['seq']), int(u['idx'])): unit_body(u) for u in final_units}
    if got_units != want_units:
        missing = sorted(set(want_units) - set(got_units))
        extra = sorted(set(got_units) - set(want_units))
        changed = sorted(k for k in set(want_units) & set(got_units) if want_units[k] != got_units[k])
        errors.append(f'the unit rows are not the plan before this migration with moved seqs: {len(missing)} missing, '
                      f'{len(extra)} extra, {len(changed)} changed, first {(missing + extra + changed)[:5]}')

    # 5. The header states the final plan's counts: 377 steps become 379, pulls and units stay, leg 0 grows by two.
    legs = len({k[0] for k in final_steps})
    want = (legs, len(final_steps), sum(1 for s in final_steps.values() if s['kind'] == 'pull'), len(final_units))
    counts = header_counts(path, 'dire_maul_east')
    if counts != want:
        errors.append(f"the header counts {counts} are not the final plan's {want}")
    if counts != (4, 379, 94, 304):
        errors.append(f'the final plan is {counts}, not (4, 379, 94, 304)')
    if sum(1 for k in final_steps if k[0] == 0) != 198 or sum(1 for k in final_steps if k[0] == 1) != 79:
        errors.append('leg 0 or leg 1 does not have its 198 or 79 rows')

    # 6. A second run writes the same rows, and applied to the plan before it the migration gives the final plan.
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


def test_dire_maul_east_group47_stand_group26_in_shot():
    """dme-r6b2-0316 (the 2026-12-11 level-58 run): group 47 as a stand pull off the Hydrospawn lane, and group 26's
    stand back inside the tank's shot.

    Step 177 (leg 0 seq 177) was a plain move to -20 -440, 16.3 yd from imp 20300018 and 19.4 yd from imp 20300019 of
    group 47, and its walk ran 2.7 yd off the Hydrospawn lane 800843820: group 47 woke on the walk, the priest died to
    a Wildspawn Imp, and step 178 found its pack dead. Seq 177 is the stand for group 47 on the spawn point of 13196
    20081628 (group 46, dead by then, -36.07 -466.93 -58.44) now, 23.9 yd from the nearest imp and 30 yd off the lane,
    and seq 178 is a stand pull from it. Step 222 (leg 1 seq 24), group 26, stood at -32.904 -394.947, 45.9-64 yd
    from its six satyrs (nothing in the tank's shot), so the row fell back to a plain pull and the tank fought inside
    the stealth camp: the priest and the warrior died. The stand goes back to -55 -397.04, 23.9 yd from the nearest
    satyr 20081661, and the pull keeps clearance 60 for the Shadowstalker 11456 that the seq 22 row did not take.
    Every other step and unit row is unchanged."""
    path = os.path.join(ROOT, 'sql', 'world', DME_GROUP47_FIX)
    if not os.path.exists(path):
        return [f'{DME_GROUP47_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip='group46_stand_lasher_reach')
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('group47_stand_group26_in_shot',
                                                              'group46_stand_lasher_reach'))
    spawns, paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def norm(r):
        return {c: round(float(v), 3) if isinstance(v, (int, float)) and not isinstance(v, bool) else str(v)
                for c, v in r.items()}

    by_step = {}
    for u in final_units:
        by_step.setdefault((int(u['leg']), int(u['seq'])), []).append(u)

    # 1. Exactly four step rows change: the two stands in x, y, z, seq 178's flags, and the two pull comments.
    changed = {}
    for key in set(final_steps) | set(cur_steps):
        a, b = final_steps.get(key), cur_steps.get(key)
        if a is None or b is None:
            errors.append(f'step {key} is added or dropped')
            continue
        na, nb = norm(a), norm(b)
        diff = {c for c in set(na) | set(nb) if na.get(c) != nb.get(c)}
        if diff:
            changed[key] = diff
    allowed = {(0, 177): {'x', 'y', 'z', 'comment'},
               (0, 178): {'flags', 'comment'},
               (1, 23): {'x', 'y', 'z', 'comment'},
               (1, 24): {'comment'}}
    if set(changed) != set(allowed):
        errors.append(f'the changed step rows are {sorted(changed)}, not {sorted(allowed)}')
    for key, cols in changed.items():
        if cols - allowed.get(key, set()):
            errors.append(f'step {key} changes {sorted(cols - allowed.get(key, set()))}')
    if len(final_steps) != len(cur_steps):
        errors.append('the migration adds or drops a step row')
    if [norm(u) for u in final_units] != [norm(u) for u in cur_units]:
        errors.append('the migration changes a unit row')

    # 2. Group 47 stands on group 46's spawn point and its pull is a stand pull.
    stand47 = final_steps.get((0, 177))
    spawn = next((s for s in spawns if int(s['guid']) == 20081628), None)
    if stand47 is None or stand47['kind'] != 'move' or math.dist(pos(stand47), (-36.07, -466.93, -58.44)) > 0.01:
        errors.append('leg 0 seq 177 is not the move -36.07 -466.93 -58.44')
    elif spawn is None or math.dist(pos(stand47), (spawn['x'], spawn['y'], spawn['z'])) > 0.01:
        errors.append('leg 0 seq 177 is not the spawn point of 13196 20081628')
    pull47 = final_steps.get((0, 178))
    if (pull47 is None or pull47['kind'] != 'pull' or str(pull47['entries']) != '13276,11457'
            or int(pull47['flags']) != 8192 or int(pull47['param']) != 0):
        errors.append('leg 0 seq 178 is not the group 47 stand pull (8192, 0)')

    # 3. Group 26's stand is back at -55 -397.04 and its pull keeps clearance 60.
    stand26 = final_steps.get((1, 23))
    if stand26 is None or stand26['kind'] != 'move' or math.dist(pos(stand26), (-55.0, -397.04, -57.52)) > 0.01:
        errors.append('leg 1 seq 23 is not the move -55 -397.04 -57.52')
    pull26 = final_steps.get((1, 24))
    if (pull26 is None or pull26['kind'] != 'pull' or str(pull26['entries']) != '11452,11453'
            or int(pull26['flags']) != 8192 or int(pull26['param']) != 60):
        errors.append('leg 1 seq 24 is not the group 26 stand pull (8192, 60)')

    # 4. In shot and outside aggro: the nearest unit of each pull is 22-26 yd from its stand (3D).
    for pull_key, stand_key in (((0, 178), (0, 177)), ((1, 24), (1, 23))):
        stand = final_steps.get(stand_key)
        cells = by_step.get(pull_key, [])
        if stand is None or not cells:
            errors.append(f'{pull_key} has no stand row or no unit rows')
            continue
        at = pos(stand)
        dists = [math.dist(at, (float(u['x']), float(u['y']), float(u['z']))) for u in cells]
        if not 22.0 <= min(dists) <= DME_IN_SHOT_NEAREST_YD:
            errors.append(f'{pull_key} nearest unit is {min(dists):.1f} yd from the stand '
                          f'(want 22-{DME_IN_SHOT_NEAREST_YD:.0f}: in the shot, outside aggro)')
        if pull_key == (1, 24) and not all(d >= 22.0 for d in dists):
            errors.append('leg 1 seq 24 has a unit inside 22 yd of its stand')

    # 5. The group 47 stand is well off the Hydrospawn lane 800843820 (2D, segments, closed loop).
    if (0, 177) in final_steps:
        nodes = paths_429[800843820]
        at = pos(final_steps[(0, 177)])
        near = min(seg_dist(at[:2], nodes[i][:2], nodes[(i + 1) % len(nodes)][:2]) for i in range(len(nodes)))
        if near < 25.0:
            errors.append(f'leg 0 seq 177 stands {near:.1f} yd from the Hydrospawn lane 800843820 (min 25)')

    # 6. The stand rules pass for both stand pulls.
    for e in dme_stand_pull_distances(final_steps, by_step, final_units, spawns, paths_429):
        if e.startswith('stand (0, 178):') or e.startswith('stand (1, 24):'):
            errors.append(e)

    # 7. The header states the final plan's counts.
    want = (len({k[0] for k in final_steps}), len(final_steps),
            sum(1 for s in final_steps.values() if s['kind'] == 'pull'), len(final_units))
    counts = header_counts(path, 'dire_maul_east')
    if counts != want:
        errors.append(f"the header counts {counts} are not the final plan's {want}")
    if counts != (4, 379, 94, 304):
        errors.append(f'the final plan is {counts}, not (4, 379, 94, 304)')

    # 8. A second run writes the same rows, and applied to the plan before it the migration gives the final plan.
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


def test_dire_maul_east_group28_stand_off_satyrs():
    """dme-r7b-0638 (the 2026-12-11 level-58 run): group 28's stand out of the satyrs' aggro.

    Step 218 (leg 1 seq 19) was the stand 5 -406 -58.55 and group 28 woke on it: the rest began there and the run was
    fighting before any stand-pull order. The stand is 20.0 yd from satyr 11453 4290271 and 23.5 yd from rogue 11452
    4290263 (inside their aggro; the priest died to the rogue), and plan_clearance flagged it 23.8 yd from the living
    lane 800843820. The stand moves 60 % of the way along the plan's own walk from seq 17 (25 -400 -58.0) to
    13 -403.6 -58.33, 25.6 yd from 4290271 and 30.1 yd from 4290263: out of the satyrs' aggro and 25.6 yd from the
    camp, inside the tank's shot. The pull stands from it. Every other step and unit row is unchanged."""
    path = os.path.join(ROOT, 'sql', 'world', DME_GROUP28_FIX)
    if not os.path.exists(path):
        return [f'{DME_GROUP28_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip='group46_stand_lasher_reach')
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('group28_stand_off_satyrs',
                                                              'group46_stand_lasher_reach'))
    spawns, _paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def norm(r):
        return {c: round(float(v), 3) if isinstance(v, (int, float)) and not isinstance(v, bool) else str(v)
                for c, v in r.items()}

    # 1. Exactly two step rows change: the stand in x, y, z and the two comments. The plan keeps its 379 rows and units.
    changed = {}
    for key in set(final_steps) | set(cur_steps):
        a, b = final_steps.get(key), cur_steps.get(key)
        if a is None or b is None:
            errors.append(f'step {key} is added or dropped')
            continue
        na, nb = norm(a), norm(b)
        diff = {c for c in set(na) | set(nb) if na.get(c) != nb.get(c)}
        if diff:
            changed[key] = diff
    allowed = {(1, 19): {'x', 'y', 'z', 'comment'}, (1, 20): {'comment'}}
    if set(changed) != set(allowed):
        errors.append(f'the changed step rows are {sorted(changed)}, not {sorted(allowed)}')
    for key, cols in changed.items():
        if cols - allowed.get(key, set()):
            errors.append(f'step {key} changes {sorted(cols - allowed.get(key, set()))}')
    if len(final_steps) != 379 or len(cur_steps) != 379:
        errors.append(f'the plan has {len(cur_steps)} rows before and {len(final_steps)} after, not 379')
    if [norm(u) for u in final_units] != [norm(u) for u in cur_units]:
        errors.append('the migration changes a unit row')

    # 2. Leg 1 seq 19 is the stand on the walk from 25 -400, and seq 20 is still group 28's stand pull.
    stand = final_steps.get((1, 19))
    if stand is None or stand['kind'] != 'move' or math.dist(pos(stand), (13.0, -403.6, -58.33)) > 0.01:
        errors.append('leg 1 seq 19 is not the move 13 -403.6 -58.33')
    pull = final_steps.get((1, 20))
    if (pull is None or pull['kind'] != 'pull' or str(pull['entries']) != '11452,11453,13276,11457'
            or int(pull['flags']) != 8192 or float(pull['radius']) != 12.5):
        errors.append('leg 1 seq 20 is not the group 28 stand pull (8192, 12.5, 11452,11453,13276,11457)')

    # 3. Out of the satyrs' aggro and in the tank's shot: 25-28 yd (2D) from 4290271, 25+ yd from 4290263.
    at = pos(stand)[:2] if stand is not None else None
    for guid in (4290271, 4290263):
        spawn = next((s for s in spawns if int(s['guid']) == guid), None)
        if at is None or spawn is None:
            errors.append(f'the stand or spawn {guid} is missing')
            continue
        d = math.dist(at, (float(spawn['x']), float(spawn['y'])))
        if d < 25.0:
            errors.append(f'leg 1 seq 19 stands {d:.1f} yd (2D) from {guid} (min 25: outside its aggro)')
        if guid == 4290271 and d > 28.0:
            errors.append(f"leg 1 seq 19 stands {d:.1f} yd (2D) from {guid} (max 28: in the tank's shot)")

    # 4. plan_clearance: the stand was its one error (23.8 yd from lane 800843820) and the stand move clears it.
    was, _warnings = PC.clearance(cur_steps, cur_units, 429, scope=PC.scope_rows((1, 19, 20)))
    if was != ['leg 1 seq 19 stand: 23.8 yd from the living lane 800843820 (want 25 or more)']:
        errors.append(f'the plan before the migration does not show the one seq 19 stand finding: {was}')
    now, _warnings = PC.clearance(final_steps, final_units, 429, scope=PC.scope_rows((1, 19, 20)))
    if now:
        errors.append(f'plan_clearance still finds errors on leg 1 seq 19-20: {now}')
    return errors


def test_dire_maul_east_stalker_ambush_off_group26():
    """dme-full5-1450 (the 2026-12-11 level-58 full run): the step 220 ambush out of group 26's and Hydrospawn's reach.

    Step 220 (leg 1 seq 22) was the ambush -57.4 -401.56 for Shadowstalker 11456 spawn 20084036, and the walk to it
    (seq 21, -12.24 -395.593) passed 22.0 yd from Hydrospawn's lane 800843820: Hydrospawn joined on the walk (fight end
    t=4122) and group 26 (the six satyrs of seq 24) joined the ambush fight, killing the priest and the tank. The ambush
    point stood 22.3 yd from group 26's rogue 20081661, and the stalker's own lane 800840360 runs west into group 26.
    The approach (seq 21) moves to -25 -390 (29.2 yd from the lane; the walks either side 25.4 and 25.45 yd) and the
    ambush to -48 -400.32 with radius 11: 9.5 yd east of the spawn (the run waits for the patroller on the spot instead
    of walking to it), 31.2 yd from group 26 and 26.3 yd from Hydrospawn's lane. Every other step and unit row is
    unchanged."""
    path = os.path.join(ROOT, 'sql', 'world', DME_STALKER_FIX)
    if not os.path.exists(path):
        return [f'{DME_STALKER_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east', skip='group46_stand_lasher_reach')
    cur_steps, cur_units = final_plan('dire_maul_east', skip=('stalker_ambush_off_group26',
                                                              'group46_stand_lasher_reach'))
    spawns, paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def norm(r):
        return {c: round(float(v), 3) if isinstance(v, (int, float)) and not isinstance(v, bool) else str(v)
                for c, v in r.items()}

    # 1. Exactly two step rows change: the approach in x, y, z and the ambush in x, y, z, radius; both comments.
    changed = {}
    for key in set(final_steps) | set(cur_steps):
        a, b = final_steps.get(key), cur_steps.get(key)
        if a is None or b is None:
            errors.append(f'step {key} is added or dropped')
            continue
        na, nb = norm(a), norm(b)
        diff = {c for c in set(na) | set(nb) if na.get(c) != nb.get(c)}
        if diff:
            changed[key] = diff
    allowed = {(1, 21): {'x', 'y', 'z', 'comment'}, (1, 22): {'x', 'y', 'z', 'radius', 'comment'}}
    if set(changed) != set(allowed):
        errors.append(f'the changed step rows are {sorted(changed)}, not {sorted(allowed)}')
    for key, cols in changed.items():
        if cols - allowed.get(key, set()):
            errors.append(f'step {key} changes {sorted(cols - allowed.get(key, set()))}')
    if len(final_steps) != 379 or len(cur_steps) != 379:
        errors.append(f'the plan has {len(cur_steps)} rows before and {len(final_steps)} after, not 379')
    if [norm(u) for u in final_units] != [norm(u) for u in cur_units]:
        errors.append('the migration changes a unit row')

    # 2. seq 21 is the approach move; seq 22 is the stalker's ambush pull, its spawn inside the radius.
    approach = final_steps.get((1, 21))
    if approach is None or approach['kind'] != 'move' or math.dist(pos(approach), (-25.0, -390.0, -58.61)) > 0.01:
        errors.append('leg 1 seq 21 is not the move -25 -390 -58.61')
    ambush = final_steps.get((1, 22))
    if (ambush is None or ambush['kind'] != 'pull' or math.dist(pos(ambush), (-48.0, -400.32, -58.39)) > 0.01
            or int(ambush['flags']) != 1 or str(ambush['entries']) != '11456' or float(ambush['radius']) != 11.0):
        errors.append("leg 1 seq 22 is not the ambush at -48 -400.32 -58.39 (1, 11.0, '11456')")
    spawn = next((s for s in spawns if int(s['guid']) == 20084036), None)
    if spawn is None or ambush is None:
        errors.append('spawn 20084036 or leg 1 seq 22 is missing')
    elif math.dist(pos(ambush)[:2], (float(spawn['x']), float(spawn['y']))) > 10.0:
        errors.append(f"spawn 20084036 is {math.dist(pos(ambush)[:2], (spawn['x'], spawn['y'])):.1f} yd (2D) from the "
                      f'ambush point (want <= 10: inside its radius 11)')

    # 3-4. Nothing still alive at the point comes within 25 yd (2D): a spawn is dead by then when a unit row of an earlier
    # (leg, seq) matches it (same entry, within 5 yd 2D); a lane is dead by then when every one of its spawns is.
    def dead_by(key):
        dead = set()
        for u in final_units:
            if (int(u['leg']), int(u['seq'])) >= key:
                continue
            for s in spawns:
                if s['entry'] == int(u['entry']) and math.dist((s['x'], s['y']),
                                                               (float(u['x']), float(u['y']))) <= 5.0:
                    dead.add(s['guid'])
        return dead

    own = {(1, 21): None, (1, 22): 20084036}
    for key in ((1, 21), (1, 22)):
        row = final_steps.get(key)
        if row is None:
            continue
        at = pos(row)
        dead = dead_by(key)
        for s in spawns:
            if abs(s['z'] - at[2]) >= 8.0 or s['guid'] in dead or s['guid'] == own[key]:
                continue
            d = math.dist(at[:2], (s['x'], s['y']))
            if d < 25.0:
                errors.append(f'leg 1 seq {key[1]} stands {d:.1f} yd (2D) from the living {s["entry"]} {s["guid"]} (min 25)')
        for pid, nodes in paths_429.items():
            if not any(abs(n[2] - at[2]) < 8.0 for n in nodes):
                continue
            if key == (1, 22) and pid == 800840360:
                continue   # the ambush's own lane: it comes to the party
            lane_spawns = [s for s in spawns if s['path'] == pid]
            if lane_spawns and all(s['guid'] in dead for s in lane_spawns):
                continue
            near = min(seg_dist(at[:2], nodes[i][:2], nodes[i + 1][:2]) for i in range(len(nodes) - 1))
            if near < 25.0:
                errors.append(f'leg 1 seq {key[1]} stands {near:.1f} yd (2D) from the living lane {pid} (min 25)')

    # 5. The two walks the change makes run 25 yd clear of Hydrospawn's lane and of group 26, sampled every 0.5 yd.
    group26 = [(float(u['x']), float(u['y'])) for u in final_units if (int(u['leg']), int(u['seq'])) == (1, 24)]
    for a_key, b_key in (((1, 19), (1, 21)), ((1, 21), (1, 22))):
        a, b = final_steps.get(a_key), final_steps.get(b_key)
        if a is None or b is None:
            continue
        wa, wb = pos(a)[:2], pos(b)[:2]
        n = max(1, int(math.ceil(math.dist(wa, wb) / 0.5)))
        samples = [(wa[0] + (wb[0] - wa[0]) * t / n, wa[1] + (wb[1] - wa[1]) * t / n) for t in range(n + 1)]
        nodes = paths_429[800843820]
        lane = min(min(seg_dist(q, nodes[i][:2], nodes[i + 1][:2]) for i in range(len(nodes) - 1)) for q in samples)
        if lane < 25.0:
            errors.append(f"the walk {a_key} -> {b_key} passes {lane:.1f} yd from Hydrospawn's lane 800843820 (min 25)")
        pack = min(min(math.dist(q, g) for g in group26) for q in samples)
        if pack < 25.0:
            errors.append(f'the walk {a_key} -> {b_key} passes {pack:.1f} yd from group 26 (min 25)')

    # 6. plan_clearance finds no error on the rows the change touches (the seq 22 joiner warning stays, measured from the
    # pull's own unit row at the spawn).
    now, _warnings = PC.clearance(final_steps, final_units, 429, scope=PC.scope_rows((1, 20, 24)))
    if now:
        errors.append(f'plan_clearance still finds errors on leg 1 seq 20-24: {now}')

    # 7. A second run writes the same rows, and applied to the plan before it the migration gives the final plan.
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


def test_dire_maul_east_group46_stand_lasher_reach():
    """dme-w2-0251 and dme-full6-0845 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): group 46's stand inside the
    Phase Lasher's kill_first reach.

    Step 176 is the stand pull of group 46 (Phase Lasher 13196 spawn 20081628 at -36.07 -466.93 and Fel Lash 13197 spawn
    20081627 at -26.03 -467.01, 10.0 yd apart) from the seq 175 stand -60 -455. From there the Phase Lasher was 26.7 yd
    off, out of kKillFirstMaxYd (15), so the fallback focus took the party to the Fel Lash 36.1 yd east, past the lasher,
    and the priest followed and died (dme-w2-0251); standing still, the whole party took the lasher's volleys and the
    priest died (dme-full6-0845). The stand moves to the midpoint of the old stand and the seq 177 point (the Phase
    Lasher's spawn): 13.4 yd from 13196 (inside the kill_first reach), 22.7 yd from 13197, 34+ yd from group 47 and
    29.6 yd from Hydrospawn's lane 800843820. Every other step and every unit row is unchanged."""
    path = os.path.join(ROOT, 'sql', 'world', DME_GROUP46_FIX)
    if not os.path.exists(path):
        return [f'{DME_GROUP46_FIX} is missing']
    errors = []
    final_steps, final_units = final_plan('dire_maul_east')
    cur_steps, cur_units = final_plan('dire_maul_east', skip='group46_stand_lasher_reach')
    spawns, paths_429 = P.read_spawns(429)

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    def norm(r):
        return {c: round(float(v), 3) if isinstance(v, (int, float)) and not isinstance(v, bool) else str(v)
                for c, v in r.items()}

    want = (-48.035, -460.965, -58.420)

    # 1. Exactly one step row changes, in x, y, z and comment; every other step row and every unit row equals the plan
    # before it, and the file's count line says 379 steps, 94 pull groups and 304 unit rows.
    changed = {}
    for key in set(final_steps) | set(cur_steps):
        a, b = final_steps.get(key), cur_steps.get(key)
        if a is None or b is None:
            errors.append(f'step {key} is added or dropped')
            continue
        na, nb = norm(a), norm(b)
        diff = {c for c in set(na) | set(nb) if na.get(c) != nb.get(c)}
        if diff:
            changed[key] = diff
    if set(changed) != {(0, 175)}:
        errors.append(f'the changed step rows are {sorted(changed)}, not [(0, 175)]')
    if changed.get((0, 175), set()) - {'x', 'y', 'z', 'comment'}:
        errors.append(f'step (0, 175) changes {sorted(changed[(0, 175)] - {"x", "y", "z", "comment"})}')
    row = final_steps.get((0, 175))
    if row is None or row['kind'] != 'move' or math.dist(pos(row), want) > 1e-9:
        errors.append(f'leg 0 seq 175 is not the move {want}: {None if row is None else pos(row)}')
    elif not str(row['comment']).startswith('pull group 46 stand'):
        errors.append(f'leg 0 seq 175\'s comment is not the group 46 stand note: {row["comment"][:60]}')
    stand = pos(row) if row is not None else want   # the geometry below is measured from the row, not the constant
    if [norm(u) for u in final_units] != [norm(u) for u in cur_units]:
        errors.append('the migration changes a unit row')
    steps = len(final_steps)
    pulls = sum(1 for r in final_steps.values() if r['kind'] == 'pull')
    if (steps, pulls, len(final_units)) != (379, 94, 304) or len(cur_steps) != 379:
        errors.append(f'the plan has {len(cur_steps)} rows before and {steps} after, {pulls} pulls, '
                      f'{len(final_units)} unit rows (want 379/94/304)')
    if header_counts(path, 'dire_maul_east') != (4, 379, 94, 304):
        errors.append(f'the count line is {header_counts(path, "dire_maul_east")}, not (4, 379, 94, 304)')

    # 2. The stand lies on the floor line the party walks from the old stand (seq 175) to the seq 177 point.
    before, after = cur_steps.get((0, 175)), cur_steps.get((0, 177))
    if before is None or after is None:
        errors.append('the plan before the migration has no (0, 175) or (0, 177) row')
    else:
        off = seg_dist(stand[:2], pos(before)[:2], pos(after)[:2])
        print(f'the new stand is {off:.3f} yd (2D) off the walk {pos(before)[:2]} -> {pos(after)[:2]} (want <= 0.5)')
        print(f"its z {stand[2]:.3f} is {abs(stand[2] - pos(before)[2]):.3f} and {abs(stand[2] - pos(after)[2]):.3f} "
              f"off the ends' z (want <= 0.2)")
        if off > 0.5:
            errors.append(f'the new stand is {off:.2f} yd (2D) off the walked line (max 0.5)')
        if abs(stand[2] - pos(before)[2]) > 0.2 or abs(stand[2] - pos(after)[2]) > 0.2:
            errors.append('the new stand is not at the walked floor line\'s z')

    # 3. The Phase Lasher is inside the kill_first reach, the Fel Lash inside the shot, and everything the party meets
    # later stays 22+ yd off (the owner rule of dme_stand_pull_distances).
    own176 = {}
    for u in final_units:
        if (int(u['leg']), int(u['seq'])) == (0, 176):
            own176[int(u['entry'])] = (float(u['x']), float(u['y']))
    for entry, low, high, why in ((13196, 12.0, 15.0, 'kKillFirstMaxYd 15'), (13197, 20.0, 26.0, f'the {DME_SHOT_YD:.0f} yd shot')):
        if entry not in own176:
            errors.append(f'the seq 176 row has no unit row for {entry}')
            continue
        d = math.dist(stand[:2], own176[entry])
        print(f'the stand is {d:.2f} yd (2D) from the {entry} unit row (want {low:.1f}-{high:.1f}: {why})')
        if not low <= d <= high:
            errors.append(f'the stand is {d:.2f} yd (2D) from {entry} (want {low:.1f}-{high:.1f})')
    for u in final_units:
        if (int(u['leg']), int(u['seq'])) == (0, 178):
            d = math.dist(stand[:2], (float(u['x']), float(u['y'])))
            print(f'the stand is {d:.2f} yd (2D) from the seq 178 unit row of {u["entry"]} (want >= 30.0)')
            if d < 30.0:
                errors.append(f'the stand is {d:.2f} yd (2D) from the seq 178 unit row of {u["entry"]} (min 30)')
    nodes = paths_429.get(800843820)
    if nodes is None:
        errors.append('spawns-map429.tsv has no lane 800843820')
    else:
        d = min(seg_dist(stand, nodes[i], nodes[(i + 1) % len(nodes)]) for i in range(len(nodes)))
        print(f'the stand is {d:.2f} yd (2D) from Hydrospawn\'s lane 800843820 (want >= 25.0)')
        if d < 25.0:
            errors.append(f"the stand is {d:.2f} yd (2D) from Hydrospawn's lane 800843820 (min 25)")

    def owner(spawn):
        best = None
        for u in final_units:
            if int(u['entry']) != spawn['entry']:
                continue
            d = math.dist(pos(u), (spawn['x'], spawn['y'], spawn['z']))
            if d <= 15.0 and (best is None or d < best[0]):
                best = (d, (int(u['leg']), int(u['seq'])))
        return None if best is None else best[1]

    living = []
    for s in spawns:
        own = owner(s)
        if own is not None and own <= (0, 176):
            continue
        living.append((math.dist(stand, (s['x'], s['y'], s['z'])), math.dist(stand[:2], (s['x'], s['y'])), s['entry'],
                       s['guid']))
    living.sort()
    for d3, d2, entry, guid in living[:3]:
        print(f'the stand is {d3:.2f} yd (3D; {d2:.2f} yd 2D) from the living {entry} {guid} (want >= 22.0: the '
              f'distance dme_stand_pull_distances uses)')
    if living and living[0][0] < 22.0:
        errors.append(f'the stand is {living[0][0]:.2f} yd from the living {living[0][2]} {living[0][3]} (min 22)')

    # 4. The stand-pull rule finds nothing new at (0, 176) and no more findings on the whole plan than before.
    before_findings = dme_stand_pull_distances(cur_steps, {}, cur_units, spawns, paths_429)
    after_findings = dme_stand_pull_distances(final_steps, {}, final_units, spawns, paths_429)
    cur176 = [e for e in before_findings if e.startswith('stand (0, 176)')]
    fin176 = [e for e in after_findings if e.startswith('stand (0, 176)')]
    print('stand-pull findings for (0, 176) before:', cur176)
    print('stand-pull findings for (0, 176) after: ', fin176)
    if [e for e in fin176 if e not in cur176]:
        errors.append(f'the new stand adds stand-pull findings: {[e for e in fin176 if e not in cur176]}')
    print(f'stand-pull findings on the whole plan: {len(before_findings)} before, {len(after_findings)} after')
    if len(after_findings) > len(before_findings):
        errors.append(f'the plan has {len(after_findings)} stand-pull findings after the move, {len(before_findings)} before')

    # 5. The file writes one step row, chosen by plan, leg, seq and kind only (no float), and nothing on legs 1-3 or the
    # plan and leg tables; a second run and a run on the plan before it write the same rows.
    text = open(path, encoding='utf-8').read()
    if text.count('UPDATE `ai_dungeon_step`') != 1:
        return errors + [f'{DME_GROUP46_FIX} is not one UPDATE of ai_dungeon_step']
    if re.search(r'\b(?:INSERT|DELETE)\b', text, re.I) or 'ai_dungeon_plan' in text or 'ai_dungeon_leg' in text:
        errors.append(f'{DME_GROUP46_FIX} writes more than the one step row')
    m_where = re.search(r'WHERE\s+(.+?);', text, re.S | re.I)
    clauses = [c.strip() for c in re.split(r'\s+AND\s+', m_where.group(1))] if m_where else []
    if m_where is None:
        errors.append(f'{DME_GROUP46_FIX} has no WHERE clause')
    else:
        named = [re.match(r'`?(\w+)`?\s*=', c) for c in clauses]
        if [g.group(1).lower() for g in named if g] != ['plan', 'leg', 'seq', 'kind'] or len(clauses) != 4:
            errors.append(f'{DME_GROUP46_FIX} chooses its row by {clauses}, not plan/leg/seq/kind only')
        if re.search(r'`?leg`?\s*=\s*[123]\b|\bABS\s*\(', m_where.group(1), re.I):
            errors.append(f'{DME_GROUP46_FIX} writes a leg 1-3 row or guards on a float')
    rows, units = apply_migration(cur_steps, list(cur_units), text, 'dire_maul_east')
    again_steps, again_units = apply_migration(rows, list(units), text, 'dire_maul_east')
    if again_steps != rows or [dict(u) for u in again_units] != [dict(u) for u in units]:
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps:
        errors.append('applied to the plan before it, the migration does not give the final plan')
    if [dict(u) for u in units] != [dict(u) for u in cur_units]:
        errors.append('the migration changes a unit row')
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
    rows, units = final_plan('blackfathom_deeps', skip=('ledge_way_back', 'threshfin_moves', 'serrakis_left'))
    without_rows, without_units = final_plan('blackfathom_deeps', skip=('sarevess_way_back', 'ledge_way_back', 'threshfin_moves',
                                                                        'serrakis_left'))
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
    rows, units = final_plan('blackfathom_deeps', skip=('threshfin_moves', 'serrakis_left'))
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('ledge_way_back', 'threshfin_moves', 'serrakis_left'))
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
    rows, units = final_plan('blackfathom_deeps', skip='serrakis_left')
    # The later ledge_wait file moves seq 0, 1 and 36..51 to the north ledge: judge this file's pinned points and comments on
    # the plan without it.
    rows_nlw, _units_nlw = final_plan('blackfathom_deeps', skip=('serrakis_left', 'ledge_wait'))
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('threshfin_moves', 'serrakis_left'))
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
    rows, units = final_plan('blackfathom_deeps', skip='ledge_wait')
    before_rows, before_units = final_plan('blackfathom_deeps', skip=('serrakis_left', 'ledge_wait'))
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
    rows, units = final_plan('blackfathom_deeps')
    before_rows, before_units = final_plan('blackfathom_deeps', skip='ledge_wait')
    # 1. The rows of leg 4 seq 0, 1 and 36..51, leg 4 contiguous 0..53, and nothing else changed.
    leg4 = sorted(k[1] for k in rows if k[0] == 4)
    if leg4 != list(range(54)):
        problems.append(f'leg 4 seqs are {leg4}, not 0..53')
    for seq in BFD_LEDGE_WAIT_ROWS:
        row = rows.get((4, seq))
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
        row = rows.get((4, seq))
        if row is None or not near:
            continue
        close = [(math.dist(zf_xyz(row), xyz), guid) for guid, xyz in near if math.dist(zf_xyz(row), xyz) < BFD_LEDGE_WAIT_MIN_YD]
        if close:
            problems.append(f'leg 4 seq {seq} stands {min(close)} from a {BFD_THRESHFIN} spawn (want {BFD_LEDGE_WAIT_MIN_YD:.0f}+)')
    # 3. No leg 4 row keeps the old dry point, except seq 5.
    old = sorted(k for k in rows if k[0] == 4 and abs(float(rows[k]['x']) - BFD_LEDGE_WAIT_OLD[0]) < 0.01
                 and abs(float(rows[k]['y']) - BFD_LEDGE_WAIT_OLD[1]) < 0.01)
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
                                    'group55_stand', 'group55_sight_stand', 'crossroads_packs'))
    old_steps, old_units = final_plan('maraudon_purple',
                                       skip=('lane_patrols', 'rests_ambush_stand', 'floor_stand_lake', 'lone_lurkers',
                                             'camps_first_rotgrip', 'group55_stand', 'group55_sight_stand', 'crossroads_packs'))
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
                                                       'group55_stand', 'group55_sight_stand', 'crossroads_packs'))
    base, base_units = final_plan('maraudon_purple',
                                  skip=('rests_ambush_stand', 'floor_stand_lake', 'lone_lurkers', 'camps_first_rotgrip',
                                        'group55_stand', 'group55_sight_stand', 'crossroads_packs'))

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
    steps, units = final_plan('maraudon_purple', skip=('lone_lurkers', 'camps_first_rotgrip', 'group55_stand',
                                                       'group55_sight_stand', 'crossroads_packs'))
    base, base_units = final_plan('maraudon_purple', skip=('floor_stand_lake', 'lone_lurkers', 'camps_first_rotgrip',
                                                           'group55_stand', 'group55_sight_stand', 'crossroads_packs'))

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
    steps, units = final_plan('maraudon_purple', skip=('camps_first_rotgrip', 'group55_stand', 'group55_sight_stand',
                                                       'crossroads_packs'))
    base, base_units = final_plan('maraudon_purple', skip=('lone_lurkers', 'camps_first_rotgrip', 'group55_stand',
                                                           'group55_sight_stand', 'crossroads_packs'))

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
MP_GROUP55_SIGHT = '2026_12_14_90_tortoisebots_plan_maraudon_purple_group55_sight_stand.sql'
MP_CROSSROADS_PACKS = '2026_12_15_05_tortoisebots_plan_maraudon_purple_crossroads_packs.sql'
MP_GROUP55_SIGHT_POINT = (622.667, -141.867, -54.261)
MP_GROUP55_SIGHT_COMMENT = ('pull stand for group 55: walk point 622.667 -141.867 (seq 157, mesh 0.00 yd), in sight of both '
                            'sludges (marap-full4-1718 step 153: none from 629.0 -147.9); 42.2 yd from lurker 20054662, 45.5 '
                            'yd from lane 800546520')
MP_GROUP55_SIGHT_FLOOR_YD = 25.0
MP_GROUP55_SIGHT_MIN_GUID = 20054668
MP_GROUP55_SIGHT_MIN_YD = 25.7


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
    steps, units = final_plan('maraudon_purple', skip=('group55_stand', 'group55_sight_stand', 'crossroads_packs'))
    before, before_units = final_plan('maraudon_purple', skip=('camps_first_rotgrip', 'group55_stand',
                                                               'group55_sight_stand', 'crossroads_packs'))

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
    steps, units = final_plan('maraudon_purple', skip=('group55_sight_stand', 'crossroads_packs'))
    before, before_units = final_plan('maraudon_purple', skip=('group55_stand', 'group55_sight_stand', 'crossroads_packs'))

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


def test_maraudon_purple_group55_sight_stand(mig=None):
    """TBF #1043, live run marap-full4-1718 (2026-12-14, level 48, AutoCc=0, StandPullPreCc=0, StallGuards=1, LosPull=1,
    from step 0, plan 1513 steps, all bosses dead, 0 wipes): step 153 paused, verbatim "stand 629.0 -147.9 -52.9 has no line
    of sight to 12222 0x000000000000008d (15.7 yd): the tank's first point with a line of sight is 12.1 yd off the stand, more
    than 8.0 yd". After the resume the shot went out with "stand pull opened: the tank stands at 622.5 -141.4 -53.8, 9.3 yd
    from the stand", and the rogue died at 623.6 -129.7 (party min 37 %). marap-s11-1324 logged the same no-sight line (15.6
    yd). The stand moves to the plan's own walk point 622.667 -141.867 -54.261 (old seq 157, mesh 0.00 yd), 0.5 yd from where
    the tank opened the pull, 10.7/15.2 yd from the two sludges, 25.7/30.7 yd from group 54, 12.3 yd from the Snake critter,
    42.2 yd from the lurker and 45.5 yd from lane 800546520. Kind, flags 0 and every other column stay; 6 legs, 1513 steps,
    135 pull groups, 392 unit rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_GROUP55_SIGHT)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"`leg` = (\d+)", code)) != {'0'} or \
            set(re.findall(r"`seq` = (\d+)", code)) != {'152'} or \
            set(re.findall(r"`kind` = '(\w+)'", code)) != {'move'}:
        errors.append('the migration does not write only maraudon_purple leg 0 seq 152 (kind move)')
    if re.findall(r"\b(?:INSERT|DELETE)\b", code) or \
            re.findall(r"^UPDATE\s+`(\w+)`", code, re.M) != ['ai_dungeon_step']:
        errors.append('the migration is not one UPDATE of ai_dungeon_step')
    steps, units = final_plan('maraudon_purple', skip='crossroads_packs')
    before, before_units = final_plan('maraudon_purple', skip=('group55_sight_stand', 'crossroads_packs'))

    def sig(r):
        return (r['kind'], int(r['entry']), round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3),
                round(float(r['radius']), 3), int(r['item']), int(r['param']), int(r['flags']), int(r['timeout_s']),
                str(r['entries']), str(r['comment']))

    def usig(u):
        return (int(u['leg']), int(u['seq']), int(u['idx']), int(u['entry']), round(float(u['x']), 3),
                round(float(u['y']), 3), round(float(u['z']), 3), u['role'], u['comment'])

    row, old = steps.get((0, 152)), before.get((0, 152))
    if row is None or old is None:
        errors.append('leg 0 seq 152 is missing')
    else:
        old_sig = sig(old)
        want = (old_sig[:2] + MP_GROUP55_SIGHT_POINT + old_sig[5:11] + (MP_GROUP55_SIGHT_COMMENT,))
        if row['kind'] != 'move' or int(row['flags']) != 0:
            errors.append(f"leg 0 seq 152 is {row['kind']!r} with flags {row['flags']!r}, not a move with flags 0")
        if sig(row) != want:
            errors.append(f'leg 0 seq 152 is {sig(row)}, not {want}')
    for key in sorted(set(steps) | set(before)):
        if key == (0, 152):
            continue
        if steps.get(key) != before.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed although the migration writes only leg 0 seq 152')
            break
    if sorted(map(str, units)) != sorted(map(str, before_units)):
        errors.append('the migration changes unit rows')
    legs = len({k[0] for k in steps})
    pulls = sum(1 for r in steps.values() if r['kind'] == 'pull')
    counts = (legs, len(steps), pulls, len(units))
    if counts != (6, 1513, 135, 392):
        errors.append(f'the plan has {counts} (legs, steps, pulls, units), not (6, 1513, 135, 392)')
    head = header_counts(mig, 'maraudon_purple')
    if head != counts:
        errors.append(f'the header counts {head} are not the rows {counts}')

    # the stand keeps the 25 yd floor from every living spawn (the Snake critter and group 55's own units excepted) and lane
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
    sp, ln = nearest_spawn(MP_GROUP55_SIGHT_POINT, (0, 152), own153), \
        nearest_lane(MP_GROUP55_SIGHT_POINT, (0, 152))
    if sp is None or ln is None:
        errors.append('leg 0 seq 152: no living spawn or lane found to measure')
    else:
        print(f'leg 0 seq 152 stand at {MP_GROUP55_SIGHT_POINT[0]:.3f} {MP_GROUP55_SIGHT_POINT[1]:.3f} '
              f'{MP_GROUP55_SIGHT_POINT[2]:.2f}: nearest living spawn {sp[2]} {sp[1]} at {sp[0]:.1f} yd, living lane '
              f'{ln[1]} at {ln[0]:.1f} yd')
        if sp[0] < MP_GROUP55_SIGHT_FLOOR_YD:
            errors.append(f'leg 0 seq 152: the living {sp[2]} {sp[1]} is {sp[0]:.1f} yd from the stand (want '
                          f'{MP_GROUP55_SIGHT_FLOOR_YD:.0f} or more)')
        if ln[0] < MP_GROUP55_SIGHT_FLOOR_YD:
            errors.append(f'leg 0 seq 152: the living lane {ln[1]} is {ln[0]:.1f} yd from the stand (want '
                          f'{MP_GROUP55_SIGHT_FLOOR_YD:.0f} or more)')
        if sp[1] != MP_GROUP55_SIGHT_MIN_GUID:
            errors.append(f'the nearest living spawn is {sp[2]} {sp[1]}, not group 54\'s 11791 {MP_GROUP55_SIGHT_MIN_GUID}')
        elif abs(sp[0] - MP_GROUP55_SIGHT_MIN_YD) > 0.1:
            errors.append(f'group 54\'s {sp[1]} is {sp[0]:.1f} yd from the stand, not the recorded '
                          f'{MP_GROUP55_SIGHT_MIN_YD} yd')

    probe = []
    for line in open(MP_MESH, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        leg, seq, kind, x, y, z, off = line.rstrip('\n').split('\t')[:7]
        probe.append((kind, float(x), float(y), float(z), float(off)))
    px, py, pz = MP_GROUP55_SIGHT_POINT
    hit = [p for p in probe if p[0] == 'move' and abs(p[1] - px) < 0.01 and abs(p[2] - py) < 0.01
           and abs(p[3] - pz) < 0.01]
    if not hit:
        errors.append(f'the stand point {px:.3f} {py:.3f} {pz:.3f} is not in {os.path.basename(MP_MESH)}')
    elif min(p[4] for p in hit) > 0.5:
        errors.append(f'the stand point in {os.path.basename(MP_MESH)} has off_yd {min(p[4] for p in hit):g} '
                      f'(want 0.5 or less)')

    rows1, units1 = apply_migration(before, before_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or sorted(map(str, units1)) != sorted(map(str, units)):
        errors.append('the migration on the plan without it is not the final plan')
    return errors


def test_maraudon_purple_crossroads_packs(mig=None):
    """Maraudon (purple) leg 0, live run marap-full6-0042 (2026-12-15, level 50): the tank and the mage died at step 121, the
    crossroads ambush (flag 1), to the Putridus Tricksters of pull groups 57 and 59 (old seq 416/417); group 61 (old seq 419) is
    the same case at step 117 (3.6 yd from the walk point, fought unplanned in two runs). The migration pulls groups 61, 59 and
    57 on the way in at leg 0 seq 117, 121 and 122 as the plain pulls they already are, moves the ambush to seq 123 (the old seq
    122 and 123 walk points go), and turns old seq 416, 417 and 419 into moves on their pull points. Counts stay 6 legs, 1513
    steps, 135 pull groups, 392 unit rows; idempotent."""
    errors = []
    mig = mig or os.path.join(ROOT, 'sql', 'world', MP_CROSSROADS_PACKS)
    if not os.path.exists(mig):
        return [f'{os.path.basename(mig)} is missing']
    text = open(mig, encoding='utf-8').read()
    code = '\n'.join(l for l in text.splitlines() if not l.startswith('--'))
    if set(re.findall(r"`plan` = '(\w+)'", code)) != {'maraudon_purple'} or \
            set(re.findall(r"`leg` = (\d+)", code)) != {'0'} or \
            set(re.findall(r"`seq` = (\d+)", code)) != {'117', '121', '122', '123', '416', '417', '419'} or \
            set(re.findall(r"^\('(\w+)', (\d+), ", code, re.M)) != {('maraudon_purple', '0')}:
        errors.append('the migration does not write only maraudon_purple leg 0 seq 117, 121, 122, 123, 416, 417 and 419')
    steps, units = final_plan('maraudon_purple')
    before, before_units = final_plan('maraudon_purple', skip='crossroads_packs')

    def xyz(r):
        return (round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3))

    def pull_row(new_key, old_key):
        new, old = steps.get(new_key), before.get(old_key)
        if new is None or old is None:
            errors.append(f'leg {new_key[0]} seq {new_key[1]} or its old seq {old_key[1]} is missing')
            return
        if new['kind'] != 'pull' or int(new['flags']) != 0:
            errors.append(f"leg {new_key[0]} seq {new_key[1]} is {new['kind']!r} with flags {new['flags']!r}, not a pull with flags 0")
        if xyz(new) != xyz(old) or round(float(new['radius']), 3) != round(float(old['radius']), 3) \
                or str(new['entries']) != str(old['entries']):
            errors.append(f'leg {new_key[0]} seq {new_key[1]} is not the old seq {old_key[1]} pull row')

    pull_row((0, 117), (0, 419))
    pull_row((0, 121), (0, 417))
    pull_row((0, 122), (0, 416))
    new_amb, old_amb = steps.get((0, 123)), before.get((0, 121))
    if new_amb is None or old_amb is None:
        errors.append('leg 0 seq 123 or the old seq 121 ambush is missing')
    elif any(new_amb.get(k) != old_amb.get(k) for k in set(new_amb) | set(old_amb) if k != 'seq'):
        errors.append(f'leg 0 seq 123 is not the old seq 121 ambush row: {new_amb} != {old_amb}')
    for seq in (416, 417, 419):
        new, old = steps.get((0, seq)), before.get((0, seq))
        if new is None or old is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        if new['kind'] != 'move' or int(new['flags']) != 0 or round(float(new['radius']), 3) != 0.0 \
                or str(new['entries']) != '':
            errors.append(f"leg 0 seq {seq} is not a move with flags 0, radius 0 and no entries")
        if xyz(new) != xyz(old):
            errors.append(f'leg 0 seq {seq} move point {xyz(new)} is not the old pull point {xyz(old)}')

    def ucols(u):
        return (int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3), round(float(u['z']), 3),
                u['role'], u['comment'])

    after_u = {(int(u['leg']), int(u['seq']), int(u['idx'])): ucols(u) for u in units}
    remap = {(0, 419): 117, (0, 417): 121, (0, 416): 122, (0, 121): 123}
    want_u = {}
    for u in before_units:
        leg, seq, idx = int(u['leg']), int(u['seq']), int(u['idx'])
        want_u[(leg, remap.get((leg, seq), seq), idx)] = ucols(u)
    for key in sorted(set(after_u) | set(want_u)):
        if after_u.get(key) != want_u.get(key):
            errors.append(f'unit row leg {key[0]} seq {key[1]} idx {key[2]} reads {after_u.get(key)}, not {want_u.get(key)}')
    for seq in (416, 417, 419):
        if any(int(u['leg']) == 0 and int(u['seq']) == seq for u in units):
            errors.append(f'a unit row is still left at leg 0 seq {seq}')

    hand = {(0, seq) for seq in (117, 121, 122, 123, 416, 417, 419)}
    for key in sorted(set(steps) | set(before)):
        if key in hand:
            continue
        if steps.get(key) != before.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed although the migration writes only leg 0 seq 117, 121, 122, '
                          '123, 416, 417 and 419')
            break
    legs = len({k[0] for k in steps})
    pulls = sum(1 for r in steps.values() if r['kind'] == 'pull')
    counts = (legs, len(steps), pulls, len(units))
    if counts != (6, 1513, 135, 392):
        errors.append(f'the plan has {counts} (legs, steps, pulls, units), not (6, 1513, 135, 392)')
    head = header_counts(mig, 'maraudon_purple')
    if head != counts:
        errors.append(f'the header counts {head} are not the rows {counts}')

    for key, row in sorted(steps.items()):
        if len(str(row['comment'])) > 255:
            errors.append(f'leg {key[0]} seq {key[1]} comment is {len(str(row["comment"]))} characters (want 255 or less)')
    for u in units:
        if len(str(u['comment'])) > 255:
            errors.append(f'unit leg {u["leg"]} seq {u["seq"]} idx {u["idx"]} comment is '
                          f'{len(str(u["comment"]))} characters (want 255 or less)')

    u57 = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == 122]
    u59 = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == 121]
    if not u57 or not u59:
        errors.append('group 57 (seq 122) or group 59 (seq 121) has no unit rows')
    amb = steps.get((0, 123))
    if amb is None or int(amb['flags']) != 1:
        errors.append('leg 0 seq 123 is not the flag-1 ambush row')
    elif not (121 < 123 and 122 < 123):
        errors.append('group 59 (seq 121) and group 57 (seq 122) do not come before the ambush (seq 123)')
    if amb is not None:
        amb_pt = (float(amb['x']), float(amb['y']))
        for u in u57:
            d = math.hypot(float(u['x']) - amb_pt[0], float(u['y']) - amb_pt[1])
            if d < 15.0:
                errors.append(f'leg 0 seq 122 unit {u["entry"]} is {d:.1f} yd from the ambush point (want 15 or more)')

    scope = lambda q: q[0] == 0 and (114 <= q[1] <= 126 or 413 <= q[1] <= 421)
    after_errors, _warnings = PC.clearance(steps, units, 349, scope=scope)
    before_errors, _warnings = PC.clearance(before, before_units, 349, scope=scope)
    if not len(after_errors) < len(before_errors):
        errors.append(f'plan_clearance finds {len(after_errors)} errors, not fewer than the {len(before_errors)} before')

    rows1, units1 = apply_migration(before, before_units, text, 'maraudon_purple', source=os.path.basename(mig))
    rows2, units2 = apply_migration(rows1, units1, text, 'maraudon_purple', source=os.path.basename(mig))
    if rows2 != rows1 or units2 != units1:
        errors.append('the migration is not idempotent')
    if rows1 != steps or sorted(map(str, units1)) != sorted(map(str, units)):
        errors.append('the migration on the plan without it is not the final plan')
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
DMW_BASE = '2026_12_03_93_tortoisebots_plan_dire_maul_west.sql'
DMW_PROTECTORS_FIX = '2026_12_09_00_tortoisebots_plan_dire_maul_west_protectors.sql'
# The eight Ironbark Protectors 11459 (world.creature of the test box, 2026-12-07: all MovementType 2, no formation, no
# smart script that wakes the treants): guid -> ring. The outer ring walks counter-clockwise along the rectangle
# x -92..120, y 208..344, the inner ring clockwise along x -83..113, y 221..331; each guard starts on a corner.
DMW_PROTECTORS = {20300036: 'outer', 20084243: 'outer', 20300038: 'outer', 20300037: 'outer',
                  20300040: 'inner', 20300039: 'inner', 20084244: 'inner', 20300041: 'inner'}
DMW_AGGRO_YD = 22.0      # level 57-59 elites against a level-60 party: 17-19 yd; nothing live may be closer than this to a stand
DMW_SHOT_MAX_YD = 29.0   # the own lane must pass within this of the stand (a ranged pull's shot of about 34 yd less the margins)
DMW_LAP_S = {'outer': 248, 'inner': 220}  # patrol lap of each ring in s (2.78 yd/s); a Protector pull row times out above it
DMW_SEEN_YD = 55.0       # a stand-pull row's centre is at most this far from its stand (the run reads a point within 60)
# Points the navmesh nearest-point read (v16 tiles of the test box, 2026-12-07) put 0.4-1.5 yd off the floor or the mesh, and
# where they are now: (leg, seq of the base plan) -> (x, y, z) before, after.
DMW_OFF_MESH = {
    (0, 22): ((-82.2, 370.933, -2.484), (-82.2, 370.933, -3.369)),
    (0, 24): ((-77.438, 369.252, -1.867), (-77.438, 369.252, -3.326)),
    (0, 38): ((-114.0, 520.0, -3.8), (-114.667, 520.0, -4.229)),
    (0, 71): ((118.067, 539.2, 28.682), (118.067, 539.2, 29.51)),
    (0, 74): ((124.8, 539.2, 28.68), (124.8, 539.2, 29.83)),
    (0, 75): ((118.067, 539.2, 28.682), (118.067, 539.2, 29.51)),
    (0, 88): ((118.067, 539.2, 28.682), (118.067, 539.2, 29.51)),
    (1, 13): ((67.0, 522.0, -4.3), (67.0, 522.933, -3.429)),
    (2, 31): ((13.5, 525.0, -4.1), (13.519, 525.007, -3.228)),
    (2, 37): ((124.8, 539.2, 28.68), (124.8, 539.2, 29.83)),
    (2, 38): ((118.067, 539.2, 28.682), (118.067, 539.2, 29.51)),
    (2, 56): ((124.8, 539.2, 28.68), (124.8, 539.2, 29.83)),
    (2, 119): ((118.067, 539.2, 28.682), (118.067, 539.2, 29.51)),
    (3, 25): ((118.067, 539.2, 28.682), (118.067, 539.2, 29.51)),
    (5, 22): ((91.4, 466.667, -4.0), (91.4, 466.667, -2.964)),
}


def dmw_final_rows(with_fix=True):
    """The dire_maul_west step and unit rows as the world database holds them: the base plan file, then (when it exists and
    with_fix) the leg 0 rewrite and the point UPDATEs of 2026_12_09_00. -> (steps {(leg, seq): row}, units [row])."""
    base = read_plan(os.path.join(ROOT, 'sql', 'world', DMW_BASE))
    steps = {(int(s['leg']), int(s['seq'])): dict(s) for s in base['ai_dungeon_step'][1]}
    units = [dict(u) for u in base['ai_dungeon_step_unit'][1]]
    path = os.path.join(ROOT, 'sql', 'world', DMW_PROTECTORS_FIX)
    if not with_fix or not os.path.exists(path):
        return steps, units
    text = open(path, encoding='utf-8').read()
    fix = P.parse_sql(text)
    for m in re.finditer(r"DELETE FROM `(ai_dungeon_step(?:_unit)?)` WHERE `plan` = 'dire_maul_west' AND `leg` = (\d+);", text):
        if m.group(1) == 'ai_dungeon_step':
            steps = {k: v for k, v in steps.items() if k[0] != int(m.group(2))}
        else:
            units = [u for u in units if int(u['leg']) != int(m.group(2))]
    for s in fix.get('ai_dungeon_step', (None, []))[1]:
        steps[(int(s['leg']), int(s['seq']))] = dict(s)
    units += [dict(u) for u in fix.get('ai_dungeon_step_unit', (None, []))[1]]
    for m in re.finditer(r"UPDATE `ai_dungeon_step` SET `x` = (\S+), `y` = (\S+), `z` = (\S+) WHERE `plan` = 'dire_maul_west' "
                         r"AND `leg` = (\d+) AND `seq` = (\d+) AND `kind` = '(\w+)';", text):
        row = steps.get((int(m.group(4)), int(m.group(5))))
        if row is not None and row['kind'] == m.group(6):
            row['x'], row['y'], row['z'] = m.group(1), m.group(2), m.group(3)
    return steps, units


def dmw_protector_errors(steps, units):
    """Issue #1005 (dmw-first-1557: the party arrived at the first plan point in the fight of two Ironbark Protectors and
    wiped twice, 16 deaths, never past step 0). The eight Protectors are patrols (waypoint paths of two rectangles, no
    formation, nothing wakes the treants); the plan point was a Protector's own spawn and the pulls were plain pulls on
    the corners. Rules of the fixed plan: the arrival is a stand out of every lane's aggro, each Protector is pulled alone
    from a stand (outer ring from the arrival stand, inner ring from a stand inside the courtyard once the outer ring is
    dead), and all eight are dead before the first treant pull."""
    errors = []
    spawns, paths = P.read_spawns(429)
    by_guid = {s['guid']: s for s in spawns}
    leg0 = sorted(q for (l, q) in steps if l == 0)
    if leg0 != list(range(len(leg0))):
        errors.append('leg 0 seqs are not 0..n-1')
    if not leg0:
        return errors + ['leg 0 is empty']

    def pt(row):
        return (float(row['x']), float(row['y']), float(row['z']))

    def lane(guid):
        nodes = paths[by_guid[guid]['path']]
        return [(n[0], n[1]) for n in nodes]

    def lane_dist(p, guid):
        nodes = lane(guid)
        return min(seg_dist(p[:2], nodes[i], nodes[(i + 1) % len(nodes)]) for i in range(len(nodes)))

    # The Protector rows: every pull naming 11459 anywhere, and every unit row of 11459.
    prot_rows = sorted(k for k, s in steps.items() if s['kind'] == 'pull' and '11459' in str(s['entries']).split(','))
    if [k for k in prot_rows if k[0] != 0]:
        errors.append(f'a Protector pull is outside leg 0: {[k for k in prot_rows if k[0] != 0]}')
    prot_units = {}
    for u in units:
        if int(u['entry']) == 11459:
            key = (int(u['leg']), int(u['seq']))
            sp = next((s for s in spawns if s['entry'] == 11459 and
                       math.dist((s['x'], s['y'], s['z']), pt(u)) <= 0.01), None)
            if sp is None:
                errors.append(f'a 11459 unit row at {pt(u)} is on no Protector spawn')
            elif sp['guid'] in prot_units:
                errors.append(f"Protector {sp['guid']} has two unit rows")
            else:
                prot_units[sp['guid']] = (key, u)
    missing = sorted(set(DMW_PROTECTORS) - set(prot_units))
    if missing:
        errors.append(f'Protectors without a unit row: {missing}')
    if len(prot_rows) != len(DMW_PROTECTORS):
        errors.append(f'{len(prot_rows)} Protector pull rows, not {len(DMW_PROTECTORS)}: one row per Protector')
    for guid, (key, u) in sorted(prot_units.items(), key=lambda kv: kv[1][0]):
        row = steps.get(key)
        if row is None or row['kind'] != 'pull' or str(row['entries']) != '11459':
            errors.append(f'Protector {guid}: its unit row is not on a pull of 11459 alone (seq {key})')
            continue
        if u['role'] != 'patrol':
            errors.append(f'Protector {guid}: unit role {u["role"]!r}, not patrol (it walks a waypoint path)')
        if sum(1 for v in units if (int(v['leg']), int(v['seq'])) == key) != 1:
            errors.append(f'Protector {guid}: its row {key} holds more than its own unit row')
        lap = DMW_LAP_S[DMW_PROTECTORS[guid]]
        if not 1.2 * lap + 10 <= int(row['timeout_s']) <= 600:
            errors.append(f'Protector {guid} (seq {key[1]}) has timeout_s {row["timeout_s"]}: the wait must hold the party at the stand for a full {lap} s lap of its ring plus the approach '
                          f'(1.2 laps + 10 s = {1.2 * lap + 10:.0f} s at least, 600 s at most) until the run reads the lap itself (#1028)')
        if not int(row['flags']) & 8192:
            errors.append(f'Protector {guid} (seq {key[1]}) is not a stand pull (flag 8192): a plain pull walks the party into its lane')
            continue
        stand = steps.get((0, key[1] - 1))
        if stand is None or stand['kind'] != 'move':
            errors.append(f'Protector {guid} (seq {key[1]}): no stand move right before its pull')
            continue
        if not 0 < int(row['param']) <= 36:
            errors.append(f'Protector {guid} (seq {key[1]}): clearance param {row["param"]} (want 1-36: the other ring lies 37 yd off)')
        at = pt(stand)
        if math.dist(at[:2], pt(row)[:2]) > DMW_SEEN_YD:
            errors.append(f'Protector {guid} (seq {key[1]}): the row centre is {math.dist(at[:2], pt(row)[:2]):.1f} yd from its stand (max {DMW_SEEN_YD:.0f})')
        own = lane_dist(at, guid)
        if not DMW_AGGRO_YD <= own <= DMW_SHOT_MAX_YD:
            errors.append(f'Protector {guid} (seq {key[1]}): its lane passes {own:.1f} yd from the stand (want {DMW_AGGRO_YD:.0f}-{DMW_SHOT_MAX_YD:.0f})')
        # Every Protector still alive at this row (its own row is this one or later) other than the own: out of aggro.
        for other, (okey, _u) in prot_units.items():
            if other == guid or okey < key:
                continue
            near = lane_dist(at, other)
            if near < DMW_AGGRO_YD:
                errors.append(f'Protector {guid} (seq {key[1]}): the stand is {near:.1f} yd from the lane of live Protector {other}')
        # Every other unit of a later row (or of no row before it) that is alive: out of aggro.
        for u2 in units:
            k2 = (int(u2['leg']), int(u2['seq']))
            if k2 > key and int(u2['entry']) != 11459 and math.dist(at[:2], pt(u2)[:2]) < DMW_AGGRO_YD:
                errors.append(f"Protector {guid} (seq {key[1]}): the stand is {math.dist(at[:2], pt(u2)[:2]):.1f} yd from a live {u2['entry']} of row {k2}")
        # The ring order: the inner ring's stand lies 12 yd off the outer lane, so every outer Protector is dead first.
        if DMW_PROTECTORS[guid] == 'inner':
            late = [g for g, (okey, _u) in prot_units.items() if DMW_PROTECTORS[g] == 'outer' and okey > key]
            if late:
                errors.append(f'Protector {guid} (inner ring, seq {key[1]}) comes before the outer Protectors {late}')
    # The arrival: step 0 is a move whose point no Protector lane (live at the start: all eight) and no other unit comes near.
    first = steps.get((0, 0))
    if first is None or first['kind'] != 'move':
        errors.append('leg 0 does not open with a move')
    else:
        at = pt(first)
        for guid in DMW_PROTECTORS:
            near = lane_dist(at, guid)
            if near < DMW_AGGRO_YD:
                errors.append(f'the arrival point is {near:.1f} yd from the lane of Protector {guid} (min {DMW_AGGRO_YD:.0f})')
        for pid, nodes in sorted(paths.items()):
            near = min(seg_dist(at[:2], nodes[i][:2], nodes[(i + 1) % len(nodes)][:2]) for i in range(len(nodes)))
            if near < DMW_AGGRO_YD and pid not in {by_guid[g]['path'] for g in DMW_PROTECTORS}:
                errors.append(f'the arrival point is {near:.1f} yd from patrol lane {pid}')
        for u2 in units:
            if int(u2['entry']) != 11459 and math.dist(at[:2], pt(u2)[:2]) < DMW_AGGRO_YD:
                errors.append(f"the arrival point is {math.dist(at[:2], pt(u2)[:2]):.1f} yd from a {u2['entry']} of row {(int(u2['leg']), int(u2['seq']))}")
    # Order: all eight Protectors die before any other pull of the plan.
    if prot_rows:
        last = max(k[1] for k in prot_rows if k[0] == 0)
        early = [(l, q) for (l, q), s in steps.items() if s['kind'] in ('pull', 'boss') and (l, q) not in prot_rows and
                 l == 0 and q < last]
        if early:
            errors.append(f'a pull or boss row comes before the last Protector pull (seq {last}): {sorted(early)[:4]}')
        # A full rest between two Protector fights, kept before the stand so a stand pull's stand stays the row right before it.
        ordered = sorted(k[1] for k in prot_rows if k[0] == 0)
        for a, b in zip(ordered, ordered[1:]):
            rests = [q for q in range(a + 1, b) if (0, q) in steps and steps[(0, q)]['kind'] == 'rest' and int(steps[(0, q)]['flags']) & 1048576]
            if not rests:
                errors.append(f'no full rest row between the Protector pulls at seq {a} and {b}')
    # The Protector pulls that stood between two route points are gone (all eight die at the entrance): the rows that bridge
    # them ('path (the Protector pulls ...') keep every hop at most 60 yd (the loader's warning; the run reads a point within
    # 60 yd), and each bridge sits where a Protector pull was: between the west-edge move and the north treants, and between the
    # east-edge move and the south-east treants.
    bridges = [q for q in leg0 if str(steps[(0, q)]['comment']).startswith('path (the Protector pulls')]
    if len(bridges) != 3:
        errors.append(f'{len(bridges)} bridge rows where the old Protector pulls stood, not 3')
    for q in bridges:
        for a_, b_ in ((q - 1, q), (q, q + 1)):
            if (0, a_) in steps and (0, b_) in steps and math.dist(pt(steps[(0, a_)]), pt(steps[(0, b_)])) > 60.0:
                errors.append(f'leg 0 seq {a_} to {b_} is {math.dist(pt(steps[(0, a_)]), pt(steps[(0, b_)])):.1f} yd (bridge rows keep hops at most 60)')
    # The navmesh snap: no off-mesh point of the list remains, each is where the nearest-point read put it.
    for (leg, seq), (before, after) in sorted(DMW_OFF_MESH.items()):
        # (leg 0 is renumbered: a point is found by its position)
        def at_point(p):
            return [s for (l, q), s in steps.items() if l == leg and s['kind'] == 'move' and
                    max(abs(float(s['x']) - p[0]), abs(float(s['y']) - p[1]), abs(float(s['z']) - p[2])) < 0.0015]
        if at_point(before):
            errors.append(f'off-mesh point {before} is still a move of leg {leg} (base seq {seq})')
        if not at_point(after):
            errors.append(f'the snapped point {after} of leg {leg} (base seq {seq}) is not in the plan')
    # plan_clearance (the shared helper of TBF #1004) on the rewritten part, leg 0 up to the first treant pull: every walk 15 yd and
    # every stand 25 yd off every living pack and lane in plan order, but the stands' lanes 24 yd (the stand pulls' own units and
    # lanes are the stand rules' above; the arrival stand and the second stand lie 24.4-25.7 yd off the other lanes, past the
    # 22 yd aggro of a level 57-59 elite). The second stand is 12 yd off the outer ring's lane, which is all dead by then: the
    # check holds only while the order above does.
    import plan_clearance as PC
    first_treant = min(q for (l, q), r in steps.items() if l == 0 and r['kind'] == 'pull' and (l, q) not in prot_rows
                       and ({'11458', '14303'} & set(str(r['entries']).split(','))))
    helper = PC.clearance_errors(steps, units, 429, stand_lane_yd=24.0, scope=lambda q: q[0] == 0 and q[1] < first_treant)
    if len(helper) > DMW_PROTECTOR_ERR_BASELINE:
        errors.append(f'plan_clearance finds {len(helper)} errors on the rewritten leg 0, more than the {DMW_PROTECTOR_ERR_BASELINE} '
                      'the plan was built against (the dev helper adds the stand-fallback walk and the lane joiner rule)')
    return errors


def test_dire_maul_west_protectors(with_fix=True):
    """Issue #1005: the Ironbark Protector patrols of the Warpwood courtyard (see dmw_protector_errors), the migration's
    shape (legs 0 and 2 and point updates only, idempotent) and its docs rows."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_PROTECTORS_FIX)
    steps, units = dmw_final_rows(with_fix)
    errors = dmw_protector_errors(steps, units)
    errors += dmw_clearance_errors(*final_plan('dire_maul_west'))
    if not with_fix:
        return errors
    if not os.path.exists(path):
        return errors + [f'{DMW_PROTECTORS_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    if 'ai_dungeon_plan' in P.parse_sql(text):
        errors.append('the leg 0 migration inserts a plan row (the plan test would treat it as the plan)')
    if re.search(r"DELETE FROM `ai_dungeon_\w+` WHERE `plan` = 'dire_maul_west';", text):
        errors.append('the migration deletes the whole plan: it is leg-scoped')
    for m in re.finditer(r"DELETE FROM `ai_dungeon_\w+` WHERE `plan` = 'dire_maul_west' AND `leg` = (\d+);", text):
        if m.group(1) not in ('0', '2'):
            errors.append(f'the migration deletes leg {m.group(1)}: it rewrites legs 0 and 2 only')
    # Idempotent: the base rows, then the migration twice: the same rows each time, equal to the python replay.
    base = read_plan(os.path.join(ROOT, 'sql', 'world', DMW_BASE))
    with sqlite3.connect(':memory:') as db:
        db.executescript('CREATE TABLE ai_dungeon_step (plan TEXT, leg INTEGER, seq INTEGER, kind TEXT, entry INTEGER,'
                         ' x REAL, y REAL, z REAL, radius REAL, item INTEGER, param INTEGER, flags INTEGER,'
                         ' timeout_s INTEGER, entries TEXT, comment TEXT);'
                         'CREATE TABLE ai_dungeon_step_unit (plan TEXT, leg INTEGER, seq INTEGER, idx INTEGER,'
                         ' entry INTEGER, x REAL, y REAL, z REAL, role TEXT, comment TEXT);')
        for s in base['ai_dungeon_step'][1]:
            db.execute('INSERT INTO ai_dungeon_step VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)', [s[c] for c in base['ai_dungeon_step'][0]])
        for u in base['ai_dungeon_step_unit'][1]:
            db.execute('INSERT INTO ai_dungeon_step_unit VALUES (?,?,?,?,?,?,?,?,?,?)', [u[c] for c in base['ai_dungeon_step_unit'][0]])
        sql = text.replace('START TRANSACTION;', 'BEGIN;')
        snap = []
        for _ in range(2):
            db.executescript(sql)
            snap.append((db.execute('SELECT COUNT(*) FROM ai_dungeon_step').fetchone()[0],
                         db.execute('SELECT COUNT(*) FROM ai_dungeon_step_unit').fetchone()[0],
                         db.execute('SELECT group_concat(leg || ":" || seq || ":" || kind || ":" || printf("%.3f,%.3f,%.3f", x, y, z), "|") '
                                    'FROM (SELECT * FROM ai_dungeon_step ORDER BY leg, seq)').fetchone()[0]))
        if snap[0] != snap[1]:
            errors.append('the migration is not idempotent (the second run changes the rows)')
        if snap[0][0] != len(steps) or snap[0][1] != len(units):
            errors.append(f'the migration leaves {snap[0][:2]} step/unit rows, the replay {(len(steps), len(units))}')
    return errors


DMW_ELDRETH_FIX = '2026_12_10_11_tortoisebots_plan_dire_maul_west_eldreth_stands.sql'


def dmw_spawn_owner(steps, units, spawn):
    """(leg, seq) of the pull row whose unit row stands on `spawn` (same entry, within 0.6 yd: the plan clearance's own-unit
    tolerance), or None. The same spawn-to-unit matching the Protector rows use, for a whole plan and for any entry."""
    best = None
    for u in units:
        key = (int(u['leg']), int(u['seq']))
        if int(u['entry']) != spawn['entry'] or steps.get(key, {}).get('kind') != 'pull':
            continue
        d = math.dist((float(u['x']), float(u['y']), float(u['z'])), (spawn['x'], spawn['y'], spawn['z']))
        if d <= 0.6 and (best is None or d < best[0]):
            best = (d, key)
    return None if best is None else best[1]


def test_dire_maul_west_eldreth_stands():
    """The dmw-full-1813 live run (2026-12-09): leg 0 step 87 (pull group 29, the four Eldreth mobs at 95-116 462-475) walked into the
    room and met two of group 28 (21-26 yd away), three tries and 8 deaths; step 27 (pull group 3) pulled from a point 22.8 yd from
    the pylon guardians 11480 and the fight drifted into them. Both pulls are stand pulls now, group 28 gets its own stand and the
    walk that used to pass both packs is gone. Checks the five rows, that nothing else moves, the stands' clearances, the plan
    header and that the migration is idempotent."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_ELDRETH_FIX)
    if not os.path.exists(path):
        return [f'{DMW_ELDRETH_FIX} is missing']
    # the plan as this file left it: later migrations rewrite leg 0 seq 91-95 and move the group 3 stand (seq 26), so this
    # file's own seq 26/27 check reads the plan without the east-stand file
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'group21_first', 'group3_east_stand', 'pylon1_stands', 'upper_room_stands',
                                                      'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'eldreth_stands', 'group21_first', 'group3_east_stand',
                                                                  'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def chk(seq, **want):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            return
        for col, val in want.items():
            if col in ('x', 'y', 'z', 'radius'):
                ok = abs(float(row[col]) - float(val)) < 1e-6
            elif col in ('entry', 'item', 'param', 'flags', 'timeout_s'):
                ok = int(row[col]) == int(val)
            else:
                ok = str(row[col]) == str(val)
            if not ok:
                errors.append(f'leg 0 seq {seq} {col} = {row[col]!r}, want {val!r}')

    chk(26, kind='move', x=56.0, y=247.0, z=-6.8, comment='pull group 3 stand')
    chk(27, kind='pull', x=75.78, y=267.27, z=-8.17, radius=11.2, entries='14303,11458', param=30, flags=8192,
        comment='pull group 3; stand pull from seq 26')
    chk(87, kind='pull', x=104.77, y=469.17, z=-4.4, radius=17.0, entries='11475,11472,11471', param=30, flags=8192,
        comment='pull group 29; stand pull from seq 86')
    chk(88, kind='move', entry=0, x=97.6, y=446.0, z=-4.4, radius=0, entries='', param=0, flags=0,
        comment='pull group 28 stand')
    chk(89, kind='pull', x=124.48, y=438.03, z=-4.39, radius=13.5, entries='11471,11475,11472', param=30, flags=8192,
        comment='pull group 28; stand pull from seq 88')

    want_units = {0: (11475, 118.562, 435.095, -4.394), 1: (11471, 123.912, 445.730, -4.393), 2: (11472, 130.976, 433.277, -4.384)}
    got_units = {int(u['idx']): (int(u['entry']), float(u['x']), float(u['y']), float(u['z']))
                 for u in units if int(u['leg']) == 0 and int(u['seq']) == 89}
    if set(got_units) != set(want_units):
        errors.append(f'leg 0 seq 89 has unit rows {sorted(got_units)}, want {sorted(want_units)}')
    else:
        for idx, want in want_units.items():
            if got_units[idx] != want:
                errors.append(f'leg 0 seq 89 unit {idx} = {got_units[idx]}, want {want}')
    if any(int(u['leg']) == 0 and int(u['seq']) == 88 for u in units):
        errors.append('leg 0 seq 88 still has unit rows (it is the stand now)')

    # Only the five rows above and the units of seqs 88/89 move: every other row is the plan without the file.
    touched_steps = {(0, 26), (0, 27), (0, 87), (0, 88), (0, 89)}
    for key in sorted(set(steps) | set(before_steps)):
        if key in touched_steps:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches seqs 26, 27, 87-89 of leg 0 only')
    touched_units = {88, 89}
    after = {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in units}
    prior = {(int(u['leg']), int(u['seq']), int(u['idx'])): u for u in before_units}
    for key in sorted(set(after) | set(prior)):
        if key[0] == 0 and key[1] in touched_units:
            continue
        if after.get(key) != prior.get(key):
            errors.append(f'unit {key} changed, but the migration touches the units of leg 0 seqs 88/89 only')

    # Each stand is 22-36 yd from every unit of its pull and 22 yd or more from every creature on its floor that is still alive.
    spawns, _paths = P.read_spawns(429)
    for stand_seq, pull_seq in ((26, 27), (86, 87), (88, 89)):
        stand = steps[(0, stand_seq)]
        at = (float(stand['x']), float(stand['y']), float(stand['z']))
        if stand['kind'] != 'move':
            errors.append(f'leg 0 seq {stand_seq} is a {stand["kind"]}, not the stand move of pull {pull_seq}')
        for u in units:
            if (int(u['leg']), int(u['seq'])) != (0, pull_seq):
                continue
            d = math.hypot(float(u['x']) - at[0], float(u['y']) - at[1])
            if not 22.0 <= d <= 36.0:
                errors.append(f'stand {stand_seq}: its pull unit {u["entry"]} is {d:.1f} yd off (want 22-36)')
        for s in spawns:
            if s['entry'] in DMW_NEUTRAL or abs(s['z'] - at[2]) > 8.0:
                continue
            owner = dmw_spawn_owner(steps, units, s)
            if owner is not None and owner < (0, pull_seq):
                continue   # pulled by an earlier row: dead by the time the party stands here
            d = math.dist(at, (s['x'], s['y'], s['z']))
            if d < DMW_AGGRO_YD:
                errors.append(f'stand {stand_seq}: {s["entry"]} (guid {s["guid"]}) spawns {d:.1f} yd from it (min {DMW_AGGRO_YD:.0f})')

    text = open(path, encoding='utf-8').read()
    m = re.search(r'^-- dire_maul_west: map 429, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if m is None:
        errors.append('the migration has no plan header line (`-- dire_maul_west: map 429, N legs, N steps, N pull groups, N unit rows`)')
    else:
        # the plan as this file left it: later migrations (the leg 1 walk file, the group 21/20 swap, the group 3 east stand)
        # change the counts
        h_steps, h_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'leg1_walk', 'group21_first', 'group3_east_stand', 'pylon1_stands',
                                                              'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
        want = (len({l for l, _q in h_steps}), len(h_steps), sum(1 for r in h_steps.values() if r['kind'] == 'pull'), len(h_units))
        got = tuple(int(x) for x in m.groups())
        if got != want:
            errors.append(f'the header says {got} legs/steps/pull groups/unit rows, the plan is {want}')

    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_LEG1_WALK_FIX = '2026_12_10_15_tortoisebots_plan_dire_maul_west_leg1_walk.sql'


def test_dire_maul_west_leg1_walk():
    """The dmw-full2-2201 live run (2026-12-09): leg 0 step 94 (pull group 20) was walked to from 54 yd away past group 21, which
    joined (a wipe); leg 1 seq 8-10 walked out and back through the Eldreth room (seq 9 'to' 29.77 547.14) past groups 0, 1, 3/18 and
    the leg 3 Phantasm before any was pulled (three wipes, then the wipe return failed). Group 20 (after the 11473 patroller on its walk, which has a stand pull of its own) and leg 1's group 0 are stand pulls
    now, the out-and-back is gone and a move back to the corridor is added after group 1's pull. Checks the rows, that nothing else
    moves, the stands' clearances, that no remaining leg 1 walk passes a later pack, the plan header and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_LEG1_WALK_FIX)
    if not os.path.exists(path):
        return [f'{DMW_LEG1_WALK_FIX} is missing']
    # the plan as this file left it: the later group 21/20 swap rewrites leg 0 seq 91-95
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'group21_first', 'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'leg1_walk', 'group21_first', 'pylon1_stands', 'upper_room_stands',
                                                                  'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def chk(key, **want):
        row = steps.get(key)
        if row is None:
            errors.append(f'leg {key[0]} seq {key[1]} is missing')
            return
        for col, val in want.items():
            if col in ('x', 'y', 'z', 'radius'):
                ok = abs(float(row[col]) - float(val)) < 1e-6
            elif col in ('entry', 'item', 'param', 'flags', 'timeout_s'):
                ok = int(row[col]) == int(val)
            else:
                ok = str(row[col]) == str(val)
            if not ok:
                errors.append(f'leg {key[0]} seq {key[1]} {col} = {row[col]!r}, want {val!r}')

    chk((0, 91), kind='move', x=127.572, y=540.348, z=28.761, comment='pull patroller 20084314 stand')
    chk((0, 92), kind='pull', x=105.613, y=531.056, z=28.602, radius=5.5, entries='11473', param=30, flags=8192,
        comment='pull patroller 20084314; stand pull from seq 91')
    got92 = [(int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'])
             for u in units if int(u['leg']) == 0 and int(u['seq']) == 92]
    if got92 != [(11473, 105.613, 531.056, 28.602, 'patrol')]:
        errors.append(f'leg 0 seq 92 unit rows are {got92}, want the one patrol-role 11473 on its spawn 20084314')
    chk((0, 93), kind='move', x=106.4, y=513.195, z=29.055, comment='pull group 20 stand')
    chk((0, 94), kind='pull', x=94.73, y=487.19, z=28.6, radius=5.4, entries='11477,11469,11470,11476,14398', param=30,
        flags=8192, comment='pull group 20; stand pull from seq 93')
    for seq in (8, 9, 10):
        if (1, seq) in steps:
            errors.append(f'leg 1 seq {seq} is still in the plan (the out-and-back walk is gone)')
        if any(int(u['leg']) == 1 and int(u['seq']) == seq for u in units):
            errors.append(f'leg 1 seq {seq} still has unit rows')
    chk((1, 11), kind='move', x=101.58, y=476.6, z=-4.396, comment='pull group 0 stand')
    chk((1, 12), kind='pull', x=101.58, y=507.6, z=-4.4, radius=14.7, entries='11471,11472', param=30, flags=8192,
        comment='pull group 0; stand pull from seq 11')
    chk((1, 15), kind='move', entry=0, x=67.0, y=522.933, z=-3.429, radius=0, item=0, param=0, flags=0, timeout_s=0, entries='',
        comment='back to the corridor (clear of the leg-3 Phantasm)')
    old13 = before_steps.get((1, 13))
    new15 = steps.get((1, 15))
    if old13 and new15:
        for col in ('kind', 'entry', 'radius', 'item', 'param', 'flags', 'timeout_s', 'entries'):
            if str(old13[col]) != str(new15[col]):
                errors.append(f'leg 1 seq 15 {col} = {new15[col]!r}, not the seq 13 value {old13[col]!r}')
    if steps.get((1, 13)) != before_steps.get((1, 13)) or steps.get((1, 14)) != before_steps.get((1, 14)):
        errors.append('leg 1 seq 13/14 changed')

    touched_steps = {(0, 91), (0, 92), (0, 93), (0, 94), (1, 8), (1, 9), (1, 10), (1, 11), (1, 12), (1, 15)}
    for key in sorted(set(steps) | set(before_steps)):
        if key in touched_steps:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 seq 91-94 and leg 1 seq 8-12/15 only')
    key_of = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))
    after = {key_of(u): u for u in units}
    prior = {key_of(u): u for u in before_units}
    if {k: v for k, v in after.items() if k[:2] != (0, 92)} != prior or [k for k in after if k[:2] == (0, 92)] != [(0, 92, 0)]:
        errors.append('a unit row changed, but the migration writes only the one unit row of leg 0 seq 92')

    spawns, _paths = P.read_spawns(429)
    for stand_key, pull_key in (((0, 91), (0, 92)), ((0, 93), (0, 94)), ((1, 11), (1, 12))):
        stand = steps[stand_key]
        at = (float(stand['x']), float(stand['y']), float(stand['z']))
        own = [u for u in units if (int(u['leg']), int(u['seq'])) == pull_key]
        if not own:
            errors.append(f'{pull_key} has no unit rows')
        for u in own:
            d = math.hypot(float(u['x']) - at[0], float(u['y']) - at[1])
            if not 22.0 <= d <= 40.0:
                errors.append(f'stand {stand_key}: its pull unit {u["entry"]} is {d:.1f} yd off (want 22-40)')
        for s in spawns:
            if s['entry'] in DMW_NEUTRAL or abs(s['z'] - at[2]) > 8.0:
                continue
            # owned by an earlier pull row (any owner: leg 3 seq 21 owns the 20084314 patroller too, a row that finds it dead)
            if any((int(u['leg']), int(u['seq'])) < pull_key and steps[(int(u['leg']), int(u['seq']))]['kind'] == 'pull'
                   and int(u['entry']) == s['entry']
                   and math.dist((float(u['x']), float(u['y']), float(u['z'])), (s['x'], s['y'], s['z'])) <= 0.6 for u in units):
                continue
            d = math.dist(at, (s['x'], s['y'], s['z']))
            if d < DMW_AGGRO_YD:
                errors.append(f'stand {stand_key}: {s["entry"]} (guid {s["guid"]}) spawns {d:.1f} yd from it (min {DMW_AGGRO_YD:.0f})')

    # no remaining walk of leg 1 passes within 10 yd of the plan's later packs (leg 1 seq 14, leg 3 seq 18 and 61)
    later = [(float(u['x']), float(u['y'])) for u in units
             if (int(u['leg']), int(u['seq'])) in ((1, 14), (3, 18), (3, 61))]
    path_pts = [(1, 7), (1, 11), (1, 13), (1, 15), (2, 0)]
    for a, b in zip(path_pts, path_pts[1:]):
        (ax, ay), (bx, by) = [(float(steps[k]['x']), float(steps[k]['y'])) for k in (a, b)]
        seg2 = (bx - ax) ** 2 + (by - ay) ** 2
        for ux, uy in later:
            t = 0.0 if seg2 == 0 else max(0.0, min(1.0, ((ux - ax) * (bx - ax) + (uy - ay) * (by - ay)) / seg2))
            d = math.hypot(ux - (ax + t * (bx - ax)), uy - (ay + t * (by - ay)))
            if d < 10.0:
                errors.append(f'the walk {a} -> {b} passes {d:.1f} yd from a later pack unit at {ux:g} {uy:g}')

    text = open(path, encoding='utf-8').read()
    m = re.search(r'^-- dire_maul_west: map 429, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if m is None:
        errors.append('the migration has no plan header line (`-- dire_maul_west: map 429, N legs, N steps, N pull groups, N unit rows`)')
    else:
        want = (len({l for l, _q in steps}), len(steps), sum(1 for r in steps.values() if r['kind'] == 'pull'), len(units))
        got = tuple(int(x) for x in m.groups())
        if got != want:
            errors.append(f'the header says {got} legs/steps/pull groups/unit rows, the plan is {want}')

    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_GROUP21_FIRST_FIX = '2026_12_10_38_tortoisebots_plan_dire_maul_west_group21_first.sql'


def test_dire_maul_west_group21_first():
    """The dmw-full4-0856 live run (2026-12-10): leg 0 step 92's 11473 patroller stand pull found nothing (its pack was cleared; the
    nearest entry left was another formation's Spectre 66 yd away), and step 94's group 20 stand pull from 106.4 513.195 fought
    eight units: group 20's five, Darter 14398 of group 21 and two Spectres 11473; the wipe had group 21's Seether 11469 and
    Sorcerer 11470 (at 116-122 484-488) among its killers. Groups 20 (x 92-96) and 21 (x 116-122) flank the x 104 corridor 25 yd
    apart, so the smaller group 21 is pulled first from the same upper-floor stand (seq 92 and 93) and group 20 second (seq 94 and
    95). Checks the five rows, the swapped unit rows, that nothing else moves, the stand's clearances, the plan header and
    idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_GROUP21_FIRST_FIX)
    if not os.path.exists(path):
        return [f'{DMW_GROUP21_FIRST_FIX} is missing']
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'group21_first', 'pylon1_stands', 'upper_room_stands',
                                                                  'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def chk(seq, **want):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            return
        for col, val in want.items():
            if col in ('x', 'y', 'z', 'radius'):
                ok = abs(float(row[col]) - float(val)) < 1e-6
            elif col in ('entry', 'item', 'param', 'flags', 'timeout_s'):
                ok = int(row[col]) == int(val)
            else:
                ok = str(row[col]) == str(val)
            if not ok:
                errors.append(f'leg 0 seq {seq} {col} = {row[col]!r}, want {val!r}')

    chk(91, kind='move', x=127.572, y=540.348, z=28.761, comment='approach path (upper floor)')
    chk(92, kind='move', entry=0, x=106.4, y=513.195, z=29.055, radius=0, param=0, flags=0, timeout_s=0, entries='',
        comment='pull group 21 stand')
    chk(93, kind='pull', x=119.98, y=487.42, z=28.6, radius=5.0, param=30, flags=8192, entries='11469,14398,11470',
        comment='pull group 21; stand pull from seq 92')
    chk(94, kind='move', entry=0, x=106.4, y=513.195, z=29.055, radius=0, param=0, flags=0, entries='',
        comment='pull group 20 stand')
    chk(95, kind='pull', x=94.73, y=487.19, z=28.6, radius=5.4, param=30, flags=8192,
        entries='11477,11469,11470,11476,14398', comment='pull group 20; stand pull from seq 94')

    def rows_at(snapshot, seq):
        return sorted((int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment'])
                      for u in snapshot if int(u['leg']) == 0 and int(u['seq']) == seq)

    for seq in (92, 94):
        if rows_at(units, seq):
            errors.append(f'leg 0 seq {seq} still has unit rows (it is a stand now)')
    if rows_at(units, 93) != rows_at(before_units, 95):
        errors.append(f'leg 0 seq 93 unit rows are {rows_at(units, 93)}, want the old seq 95 rows {rows_at(before_units, 95)}')
    if rows_at(units, 95) != rows_at(before_units, 94):
        errors.append(f'leg 0 seq 95 unit rows are {rows_at(units, 95)}, want the old seq 94 rows {rows_at(before_units, 94)}')

    # Only leg 0 seq 91-95 and the unit rows of seqs 92-95 move: every other row is the plan without the file.
    touched = {(0, q) for q in range(91, 96)}
    for key in sorted(set(steps) | set(before_steps)):
        if key in touched:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 seq 91-95 only')
    key_of = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))
    after = {key_of(u): u for u in units}
    prior = {key_of(u): u for u in before_units}
    for key in sorted(set(after) | set(prior)):
        if key[0] == 0 and key[1] in (92, 93, 94, 95):
            continue
        if after.get(key) != prior.get(key):
            errors.append(f'unit {key} changed, but the migration writes the unit rows of leg 0 seqs 92-95 only')

    # The stand is 22-40 yd flat from every unit of both pulls (27.3-32.7 from group 21, 23.7-31.8 from group 20).
    stand = steps[(0, 92)]
    at = (float(stand['x']), float(stand['y']))
    for seq in (93, 95):
        for u in units:
            if (int(u['leg']), int(u['seq'])) != (0, seq):
                continue
            d = math.hypot(float(u['x']) - at[0], float(u['y']) - at[1])
            if not 22.0 <= d <= 40.0:
                errors.append(f'stand 92: its pull unit {u["entry"]} of seq {seq} is {d:.1f} yd off (want 22-40)')
    # Each group 21 unit's line to the stand stays clear of group 20's pack (the old walk passed 20 yd from it).
    g21 = [(float(u['x']), float(u['y'])) for u in units if (int(u['leg']), int(u['seq'])) == (0, 93)]
    g20 = [(float(u['x']), float(u['y'])) for u in units if (int(u['leg']), int(u['seq'])) == (0, 95)]
    for a in g21:
        for b in g20:
            d = seg_dist(b, a, at)
            if d < 17.0:
                errors.append(f'the line from group 21 unit {a} to the stand passes {d:.1f} yd from group 20 unit {b} (min 17)')

    text = open(path, encoding='utf-8').read()
    if 'ai_dungeon_plan' in P.parse_sql(text):
        errors.append('the migration inserts a plan row (the plan test would treat it as the plan)')
    m = re.search(r'^-- dire_maul_west: map 429, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if m is None:
        errors.append('the migration has no plan header line (`-- dire_maul_west: map 429, N legs, N steps, N pull groups, N unit rows`)')
    else:
        want = (len({l for l, _q in steps}), len(steps), sum(1 for r in steps.values() if r['kind'] == 'pull'), len(units))
        got = tuple(int(x) for x in m.groups())
        if got != want:
            errors.append(f'the header says {got} legs/steps/pull groups/unit rows, the plan is {want}')

    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_FULL_RESTS_FIX = '2026_12_10_52_tortoisebots_plan_dire_maul_west_full_rests.sql'


def test_dire_maul_west_full_rests():
    """The dmw-fall-1942 live run (2026-12-10): both losses came neither from the route nor from reaching a row but from a pull right
    after a hard fight. Step 79 (pull group 18) ended at party min 43 %; step 80 (pull group 19: 14398, 11470, 11469, 2 x 11476)
    rested 8 s and wiped at once (Sorcerer 11470 x2, Seether 11469), and after the wipe's revive and a full rest the same pull
    passed at 20 %. Its second try ended at 20 %, and 21 s later step 87 (pull group 29, the stand pull from seq 86) lost four of
    the party to Eldreth Spirit 11472 within 45 s. The fix gives both pulls a `rest` row to the full lines (flag 1048576,
    kPlanFlagRestFull): seq 80 at the seq 78 point on the lower floor, 56.6 yd flat from the nearest group 19 unit, and seq 85 (the
    row before the seq 86 stand) at its own point. Group 19's row and its five unit rows move to seq 81 and the seq 81 approach move
    is dropped, so no step is added or removed. Checks the rows, that nothing else moves, the rest points' clearances, the hops,
    the plan header and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_FULL_RESTS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_FULL_RESTS_FIX} is missing']
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'full_rests', 'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def chk(seq, **want):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            return
        for col, val in want.items():
            if col in ('x', 'y', 'z', 'radius'):
                ok = abs(float(row[col]) - float(val)) < 1e-6
            elif col in ('entry', 'item', 'param', 'flags', 'timeout_s'):
                ok = int(row[col]) == int(val)
            else:
                ok = str(row[col]) == str(val)
            if not ok:
                errors.append(f'leg 0 seq {seq} {col} = {row[col]!r}, want {val!r}')

    chk(80, kind='rest', entry=0, x=22.067, y=453.333, z=-23.057, radius=0, item=0, param=0, flags=1048576, timeout_s=0,
        entries='', comment='rest to the full lines before pull group 19 (dmw-fall-1942)')
    chk(81, kind='pull', entry=0, x=46.56, y=507.82, z=-3.57, radius=5.0, item=0, param=0, flags=0, timeout_s=0,
        entries='11476,11470,14398,11469', comment='pull group 19; after a full rest (dmw-fall-1942)')
    chk(85, kind='rest', entry=0, x=79.628, y=451.385, z=-3.518, radius=0, item=0, param=0, flags=1048576, timeout_s=0,
        entries='', comment='rest to the full lines before pull group 29 (dmw-fall-1942)')
    chk(86, kind='move', entry=0, x=84.985, y=449.762, z=-3.518, radius=0, item=0, param=0, flags=0, timeout_s=0,
        entries='', comment='approach path')
    chk(87, kind='pull', x=104.77, y=469.17, z=-4.4, radius=17.0, param=30, flags=8192,
        comment='pull group 29; stand pull from seq 86')

    def rows_at(snapshot, seq):
        return sorted((int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment'])
                      for u in snapshot if int(u['leg']) == 0 and int(u['seq']) == seq)

    if rows_at(units, 80):
        errors.append(f'leg 0 seq 80 still has unit rows {rows_at(units, 80)} (it is the rest now)')
    if rows_at(units, 81) != rows_at(before_units, 80):
        errors.append(f'leg 0 seq 81 unit rows are {rows_at(units, 81)}, want the old seq 80 rows {rows_at(before_units, 80)}')

    # Only leg 0 seq 80, 81 and 85 and the pull's own unit rows move: every other row is the plan without the file.
    touched = {(0, q) for q in (80, 81, 85)}
    for key in sorted(set(steps) | set(before_steps)):
        if key in touched:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 seq 80, 81 and 85 only')
    key_of = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))
    after = {key_of(u): u for u in units}
    prior = {key_of(u): u for u in before_units}
    for key in sorted(set(after) | set(prior)):
        if key[0] == 0 and key[1] in (80, 81):
            continue
        if after.get(key) != prior.get(key):
            errors.append(f'unit {key} changed, but the migration writes the unit rows of leg 0 seqs 80 and 81 only')

    leg0 = sorted(q for (l, q) in steps if l == 0)
    if leg0 != list(range(len(leg0))):
        errors.append(f'leg 0 seqs are not 0..{len(leg0) - 1}')
    if len(steps) != 480 or sum(1 for r in steps.values() if r['kind'] == 'pull') != 84 or len(units) != 264:
        errors.append(f'the plan is {len(steps)} steps, {sum(1 for r in steps.values() if r["kind"] == "pull")} pull groups, '
                      f'{len(units)} unit rows (want 480, 84, 264: no step added or dropped)')

    # Each pull is entered from a rest row to the full lines: seq 80 right before group 19's pull at seq 81, seq 85 before the stand
    # at seq 86 of group 29's stand pull. No rest row carries any flag but kPlanFlagRestFull (DungeonPlanPolicy.h).
    for seq, what in ((80, 'pull group 19'), (85, 'pull group 29')):
        row = steps[(0, seq)]
        if row['kind'] != 'rest':
            errors.append(f'leg 0 seq {seq} is {row["kind"]!r}, not the rest row before {what}')
        elif int(row['flags']) != 1048576:
            errors.append(f'leg 0 seq {seq} flags = {row["flags"]}, want 1048576 (kPlanFlagRestFull) alone')
    for seq in leg0:
        if steps[(0, seq)]['kind'] == 'rest' and int(steps[(0, seq)]['flags']) != 1048576:
            errors.append(f'leg 0 seq {seq} is a rest row with flags {steps[(0, seq)]["flags"]} (only 1048576 is allowed)')
    if steps[(0, 81)]['kind'] != 'pull':
        errors.append('leg 0 seq 81 is not the group 19 pull (the rest sits right before it)')

    # The lower-floor rest stands out of group 19 (>= 40 yd 3D) and the seq 85 rest out of group 29 (>= 22 yd 3D); each rest is
    # also within the loader's 60 yd of the point the party walks to next, so the row does not turn either pull into a long walk.
    for rest_seq, pull_seq, want, nxt in ((80, 81, 40.0, (46.56, 507.82)), (85, 87, 22.0, (84.985, 449.762))):
        rest = tuple(float(steps[(0, rest_seq)][c]) for c in 'xyz')
        own = [tuple(float(u[c]) for c in 'xyz') for u in units if int(u['leg']) == 0 and int(u['seq']) == pull_seq]
        if not own:
            errors.append(f'leg 0 seq {pull_seq} has no unit rows')
        for at in own:
            d = math.dist(rest, at)
            if d < want:
                errors.append(f'the seq {rest_seq} rest is {d:.1f} yd from a seq {pull_seq} unit (want {want:.0f} or more)')
        d = math.hypot(rest[0] - nxt[0], rest[1] - nxt[1])
        if d > 60.0:
            errors.append(f'the seq {rest_seq} rest is {d:.1f} yd flat from {nxt} (want 60 or less)')

    # Hops: no pair of consecutive leg 0 rows from seq 78 to 88 that is not a pull row's hop is over the loader's 60 yd, and the
    # move-to-move hops over the stretch stay as many as before. Seq 81's via point is already one (78 -> 81, 69.2 yd) and the
    # deletion merges it into 78 -> 82 (71.4 yd): still one, so the file adds no new long hop.
    def long_moves(snapshot):
        last = None
        out = []
        for q in range(78, 89):
            row = snapshot.get((0, q))
            if row is None or row['kind'] not in ('move', 'move_direct', 'move_hop_exact'):
                continue
            at = tuple(float(row[c]) for c in 'xyz')
            if last is not None and math.dist(last, at) > 60.0:
                out.append(q)
            last = at
        return out
    if len(long_moves(steps)) > len(long_moves(before_steps)):
        errors.append(f'leg 0 seqs 78-88 hold {len(long_moves(steps))} move hop(s) over 60 yd, the plan without the file '
                      f'{len(long_moves(before_steps))}')
    for q in range(78, 88):
        a, b = steps.get((0, q)), steps.get((0, q + 1))
        if a is None or b is None or 'pull' in (a['kind'], b['kind']):
            continue
        if math.hypot(float(a['x']) - float(b['x']), float(a['y']) - float(b['y'])) > 60.0:
            errors.append(f'leg 0 seq {q} -> {q + 1} is over 60 yd flat ({a["comment"]} -> {b["comment"]})')

    text = open(path, encoding='utf-8').read()
    if 'ai_dungeon_plan' in P.parse_sql(text):
        errors.append('the migration inserts a plan row (the plan test would treat it as the plan)')
    m = re.search(r'^-- dire_maul_west: map 429, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if m is None:
        errors.append('the migration has no plan header line (`-- dire_maul_west: map 429, N legs, N steps, N pull groups, N unit rows`)')
    else:
        want = (len({l for l, _q in steps}), len(steps), sum(1 for r in steps.values() if r['kind'] == 'pull'), len(units))
        got = tuple(int(x) for x in m.groups())
        if got != want:
            errors.append(f'the header says {got} legs/steps/pull groups/unit rows, the plan is {want}')

    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_GROUP3_EAST_STAND_FIX = '2026_12_11_27_tortoisebots_plan_dire_maul_west_group3_east_stand.sql'


def test_dire_maul_west_group3_east_stand():
    """The dmw-r4-2241 live run (2026-12-10): group 3's pull (leg 0 step 27) took two Arcane Aberrations 11480 of the next treant
    pack, and the fight drifted 10-26 yd west of the stand at 56 247 into the pylon guardians 39-40 yd from it: the backline
    stood between the pack and the pylons, and the party wiped at step 27 (as in dmw-full-1813 and dmw-2-1715). The fix moves
    seq 26's stand 34 yd east, to 90.0 243.67 on the line between the old stand and leg 0 seq 140, so the party stands east of
    the pack, 70+ yd from every 11480/11483. Checks the two rows, that nothing else moves, the stand's distances and hops, the
    counts, the plan header and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_GROUP3_EAST_STAND_FIX)
    if not os.path.exists(path):
        return [f'{DMW_GROUP3_EAST_STAND_FIX} is missing']
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'group3_east_stand', 'pylon1_stands', 'upper_room_stands',
                                                                  'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def chk(seq, **want):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            return
        for col, val in want.items():
            if col in ('x', 'y', 'z', 'radius'):
                ok = abs(float(row[col]) - float(val)) < 1e-6
            elif col in ('entry', 'item', 'param', 'flags', 'timeout_s'):
                ok = int(row[col]) == int(val)
            else:
                ok = str(row[col]) == str(val)
            if not ok:
                errors.append(f'leg 0 seq {seq} {col} = {row[col]!r}, want {val!r}')

    chk(26, kind='move', entry=0, x=90.0, y=243.67, z=-5.49, radius=0, item=0, param=0, flags=0, timeout_s=0, entries='',
        comment='pull group 3 stand (east of the pack, 70 yd from the pylon guardians; dmw-r4-2241)')
    chk(27, kind='pull', entry=0, x=75.78, y=267.27, z=-8.17, radius=11.2, item=0, param=30, flags=8192, timeout_s=0,
        entries='14303,11458', comment='pull group 3; stand pull from seq 26 (east stand, dmw-r4-2241)')

    # Only the two rows above move: every other step and every unit row is the plan without the file.
    touched = {(0, 26), (0, 27)}
    for key in sorted(set(steps) | set(before_steps)):
        if key in touched:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 seqs 26 and 27 only')
    key_of = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))
    after = {key_of(u): u for u in units}
    prior = {key_of(u): u for u in before_units}
    if after != prior:
        changed = sorted(k for k in set(after) | set(prior) if after.get(k) != prior.get(k))
        errors.append(f'unit rows {changed} changed, but the migration writes no unit row')
    if len(steps) != 480 or sum(1 for r in steps.values() if r['kind'] == 'pull') != 84 or len(units) != 264:
        errors.append(f'the plan is {len(steps)} steps, {sum(1 for r in steps.values() if r["kind"] == "pull")} pull groups, '
                      f'{len(units)} unit rows (want 480, 84, 264: no step added or dropped)')

    # The east stand: 22-31 yd 3D from group 3's three units, 60 yd or more from every pylon guardian (the pull's fight drifted
    # into them from the old stand 39-40 yd off), and on the walk: 62 yd from the approach point, 28 yd to the pull's centre.
    stand = tuple(float(steps[(0, 26)][c]) for c in 'xyz')
    own = [tuple(float(u[c]) for c in 'xyz') for u in units if int(u['leg']) == 0 and int(u['seq']) == 27]
    if len(own) != 3:
        errors.append(f'leg 0 seq 27 has {len(own)} unit rows, want its 3 treants')
    for at in own:
        d = math.dist(stand, at)
        if not 22.0 <= d <= 31.0:
            errors.append(f'the seq 26 stand is {d:.1f} yd from a seq 27 unit (want 22-31)')
    pylons = [tuple(float(u[c]) for c in 'xyz') for u in units
              if int(u['leg']) == 0 and int(u['seq']) in (31, 32) and int(u['entry']) in (11480, 11483)]
    if len(pylons) != 8:
        errors.append(f'leg 0 seqs 31/32 hold {len(pylons)} pylon guardian unit rows, want 8')
    for at in pylons:
        d = math.dist(stand, at)
        if d < 60.0:
            errors.append(f'the seq 26 stand is {d:.1f} yd from a pylon guardian (want 60 or more)')
    hop25 = math.dist(tuple(float(steps[(0, 25)][c]) for c in 'xyz'), stand)
    hop26 = math.dist(stand, tuple(float(steps[(0, 27)][c]) for c in 'xyz'))
    if hop25 > 65.0:
        errors.append(f'the hop seq 25 -> 26 is {hop25:.1f} yd (want 65 or less)')
    if hop26 > 30.0:
        errors.append(f'the hop seq 26 -> 27 is {hop26:.1f} yd (want 30 or less)')

    text = open(path, encoding='utf-8').read()
    m = re.search(r'^-- dire_maul_west: map 429, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if m is None:
        errors.append('the migration has no plan header line (`-- dire_maul_west: map 429, N legs, N steps, N pull groups, N unit rows`)')
    else:
        want = (len({l for l, _q in steps}), len(steps), sum(1 for r in steps.values() if r['kind'] == 'pull'), len(units))
        got = tuple(int(x) for x in m.groups())
        if got != want:
            errors.append(f'the header says {got} legs/steps/pull groups/unit rows, the plan is {want}')

    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_PYLON1_STANDS_FIX = '2026_12_11_28_tortoisebots_plan_dire_maul_west_pylon1_stands.sql'


def test_dire_maul_west_pylon1_stands():
    """The dmw-r5a-0258 live run (2026-12-11): step 31 (pull group 6) walked the party into the middle of pylon 1's eight static
    guardians (11.5-13 yd from the pylon at 12.941 277.931, 8.3-9.8 yd apart) with the healer within reach of all of them, and the
    priest died first. The north pylon's ring was already rebuilt as six 1-2 unit stand pulls (2026_12_09_00), which the
    dmw-r4-2241 run passed with no deaths; leg 0 seqs 30-33 are rewritten the same way, six guardian stand pulls with a full rest
    and a far stand after each, and the old seq 34-147 move down by 17. Checks the 21 new rows, that the rest of the plan is the
    old plan shifted, the stands' clearances, the catch-all pull and the pylon hold, the clearance findings the ring still leaves
    and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_PYLON1_STANDS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_PYLON1_STANDS_FIX} is missing']
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pylon1_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The 21 rows the migration writes: kind, entry, x/y/z, radius, param, flags, timeout_s, entries.
    want = {
        30: ('move', 0, 47.0, 268.0, -8.0, 0.0, 0, 0, 0, ''),
        31: ('pull', 0, 23.350, 273.459, -8.082, 8.0, 25, 8192, 0, '11480,11483'),
        32: ('rest', 0, 47.0, 268.0, -8.0, 0.0, 0, 1048576, 0, ''),
        33: ('move', 0, 42.0, 278.0, -8.0, 0.0, 0, 0, 0, ''),
        34: ('move', 0, 33.0, 307.5, -7.5, 0.0, 0, 0, 0, ''),
        35: ('pull', 0, 18.001, 288.028, -8.746, 8.0, 25, 8192, 0, '11483'),
        36: ('rest', 0, 33.0, 307.5, -7.5, 0.0, 0, 1048576, 0, ''),
        37: ('move', 0, 39.5, 263.0, -7.5, 0.0, 0, 0, 0, ''),
        38: ('pull', 0, 13.335, 265.504, -7.479, 5.0, 25, 8192, 0, '11483'),
        39: ('rest', 0, 39.5, 263.0, -7.5, 0.0, 0, 1048576, 0, ''),
        40: ('move', 0, 28.0, 298.0, -7.8, 0.0, 0, 0, 0, ''),
        41: ('pull', 0, 4.868, 286.170, -8.496, 5.0, 25, 8192, 0, '11480'),
        42: ('rest', 0, 28.0, 298.0, -7.8, 0.0, 0, 1048576, 0, ''),
        43: ('move', 0, 27.0, 255.0, -6.8, 0.0, 0, 0, 0, ''),
        44: ('pull', 0, 4.513, 268.919, -8.034, 5.0, 25, 8192, 0, '11480'),
        45: ('rest', 0, 27.0, 255.0, -6.8, 0.0, 0, 1048576, 0, ''),
        46: ('move', 0, 22.0, 292.0, -7.8, 0.0, 0, 0, 0, ''),
        47: ('pull', 0, 0.184, 277.584, -8.356, 5.0, 25, 8192, 0, '11483'),
        48: ('rest', 0, 22.0, 292.0, -7.8, 0.0, 0, 1048576, 0, ''),
        49: ('pull', 0, 22.263, 286.032, -8.677, 45.0, 0, 0, 0, '11480,11483'),
        50: ('hold', 177259, 12.941, 277.931, -8.933, 45.0, 1, 16, 120, ''),
    }
    for seq, w in sorted(want.items()):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (str(row['kind']), int(row['entry']), float(row['x']), float(row['y']), float(row['z']), float(row['radius']),
               int(row['param']), int(row['flags']), int(row['timeout_s']), str(row['entries']))
        if (got[:2] != w[:2] or any(abs(a - b) > 1e-6 for a, b in zip(got[2:6], w[2:6])) or got[6:] != w[6:]):
            errors.append(f'leg 0 seq {seq} = {got}, want {w}')

    # 2. The guardian unit rows of the six stand pulls and the catch-all: entry, point, role and comment.
    want_units = {
        31: [(11480, 22.290, 268.930, -7.756), (11483, 24.409, 277.987, -8.408)],
        35: [(11483, 22.263, 286.032, -8.677), (11483, 13.739, 290.024, -8.814)],
        38: [(11483, 13.335, 265.504, -7.479)],
        41: [(11480, 4.868, 286.170, -8.496)],
        44: [(11480, 4.513, 268.919, -8.034)],
        47: [(11483, 0.184, 277.584, -8.356)],
        49: [(11480, 4.513, 268.919, -8.034), (11480, 22.290, 268.930, -7.756), (11480, 4.868, 286.170, -8.496),
             (11483, 13.335, 265.504, -7.479), (11483, 0.184, 277.584, -8.356), (11483, 24.409, 277.987, -8.408),
             (11483, 22.263, 286.032, -8.677), (11483, 13.739, 290.024, -8.814)],
    }
    for seq in range(30, 51):
        rows = sorted((u for u in units if int(u['leg']) == 0 and int(u['seq']) == seq), key=lambda u: int(u['idx']))
        got = [(int(u['entry']), float(u['x']), float(u['y']), float(u['z'])) for u in rows]
        w = want_units.get(seq, [])
        if len(got) != len(w) or any(g[0] != x[0] or any(abs(a - b) > 1e-6 for a, b in zip(g[1:], x[1:]))
                                     for g, x in zip(got, w)):
            errors.append(f'leg 0 seq {seq} unit rows = {got}, want {w}')
        for u in rows:
            if str(u['role']) != 'pack' or str(u['comment']) != '':
                errors.append(f'leg 0 seq {seq} unit {u["idx"]} role/comment = {u["role"]!r}/{u["comment"]!r}, want pack and empty')

    # 3. Nothing else moves: leg 0 seqs 0-29 stay, old seq 34-147 become 51-164 unchanged (rows and unit rows), legs 1-5 stay.

    def same_row(a, b):
        # a shifted row keeps every column but its own seq
        return a is not None and b is not None and {k: v for k, v in a.items() if k != 'seq'} == \
            {k: v for k, v in b.items() if k != 'seq'}

    for key, row in before_steps.items():
        if key[0] != 0:
            if steps.get(key) != row:
                errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 only')
        elif key[1] < 30:
            if steps.get(key) != row:
                errors.append(f'leg 0 seq {key[1]} changed, but the migration starts at seq 30')
        elif key[1] < 34:
            continue
        elif not same_row(steps.get((0, key[1] + 17)), row):
            errors.append(f'leg 0 seq {key[1]} did not move to seq {key[1] + 17} unchanged')
    key_of = lambda u: (int(u['leg']), int(u['seq']), int(u['idx']))
    after = {key_of(u): u for u in units}
    prior = {key_of(u): u for u in before_units}
    for k, u in prior.items():
        if k[0] != 0 or k[1] < 30:
            if after.get(k) != u:
                errors.append(f'leg {k[0]} seq {k[1]} unit {k[2]} changed, but the migration leaves that row alone')
        elif k[1] >= 34 and not same_row(after.get((0, k[1] + 17, k[2])), u):
            errors.append(f'leg 0 seq {k[1]} unit {k[2]} did not move to seq {k[1] + 17} unchanged')
    n_pull = sum(1 for r in steps.values() if r['kind'] == 'pull')
    if (len(steps), n_pull, len(units)) != (497, 89, 272):
        errors.append(f'the plan is {len(steps)} steps, {n_pull} pull groups, {len(units)} unit rows (want 497, 89, 272)')
    leg0 = sorted(s for l, s in steps if l == 0)
    if leg0 != list(range(0, 165)):
        errors.append('leg 0 seqs are not contiguous from 0 to 164')

    # 4. The six stands: each stand pull is reached from a move, owns one or two guardians and stands 24-27 yd (2D) from them;
    # every guardian it leaves alive is 25 yd or more off, group 8/9 (seqs 51/52) 30 yd or more; each guardian is owned once.
    spawns, _ = P.read_spawns(429)
    pylon = (12.941, 277.931)
    guards = [s for s in spawns if s['entry'] in (11480, 11483)
              and math.hypot(s['x'] - pylon[0], s['y'] - pylon[1]) <= 20.0]
    if len(guards) != 8:
        errors.append(f'{len(guards)} pylon 1 guardian spawns stand within 20 yd of the pylon, want 8')
    owner = {}
    done = set()
    for q in (31, 35, 38, 41, 44, 47):
        row = steps.get((0, q))
        if row is None or row['kind'] != 'pull':
            errors.append(f'leg 0 seq {q} is missing or not a pull')
            continue
        if not int(row['flags']) & 8192:
            errors.append(f'leg 0 seq {q} is not a stand pull (flag 8192)')
        stand = steps.get((0, q - 1))
        if stand is None or stand['kind'] != 'move':
            errors.append(f'leg 0 seq {q} is not reached from a move (its stand)')
            continue
        own = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == q]
        if not 1 <= len(own) <= 2:
            errors.append(f'leg 0 seq {q} owns {len(own)} guardians, want one or two')
        here = {}
        for u in own:
            d = math.hypot(float(u['x']) - float(stand['x']), float(u['y']) - float(stand['y']))
            if not 24.0 <= d <= 27.0:
                errors.append(f'the leg 0 seq {q} stand is {d:.1f} yd (2D) from its own unit at seq {q} idx {u["idx"]} (want 24-27)')
            for s in guards:
                if s['entry'] == int(u['entry']) and abs(s['x'] - float(u['x'])) < 0.6 and abs(s['y'] - float(u['y'])) < 0.6:
                    here.setdefault(s['guid'], u)
        for u in own:
            if not any(s['entry'] == int(u['entry']) and abs(s['x'] - float(u['x'])) < 0.6 and abs(s['y'] - float(u['y'])) < 0.6
                       for s in guards):
                errors.append(f'leg 0 seq {q} unit {u["idx"]} stands on no pylon guardian spawn')
        for s in guards:
            if s['guid'] in here or s['guid'] in done:
                continue
            d = math.hypot(s['x'] - float(stand['x']), s['y'] - float(stand['y']))
            if d < 25.0:
                errors.append(f'the leg 0 seq {q} stand is {d:.1f} yd from living pylon guardian {s["guid"]} (want 25 or more)')
        for u in units:
            if int(u['leg']) == 0 and int(u['seq']) in (51, 52):
                d = math.hypot(float(u['x']) - float(stand['x']), float(u['y']) - float(stand['y']))
                if d < 30.0:
                    errors.append(f'the leg 0 seq {q} stand is {d:.1f} yd from a group 8/9 unit at seq {u["seq"]} (want 30 or more)')
        for guid in here:
            owner.setdefault(guid, []).append(q)
        done.update(here)
    if sorted(owner) != sorted(s['guid'] for s in guards):
        errors.append(f'the six stand pulls own {len(owner)} pylon guardian spawns, want all 8')
    for guid, qs in sorted(owner.items()):
        if len(qs) != 1:
            errors.append(f'pylon guardian {guid} is owned by {len(qs)} stand pulls ({qs}), want 1')

    # 5. The catch-all pull and the pylon hold.
    catch_row = steps.get((0, 49), {})
    if str(catch_row.get('entries')) != '11480,11483':
        errors.append('leg 0 seq 49 entries are not 11480,11483')
    catch = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == 49]
    got = sorted((int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in catch)
    want_catch = sorted((s['entry'], round(s['x'], 3), round(s['y'], 3)) for s in guards)
    if got != want_catch:
        errors.append(f'the seq 49 catch-all pull has {len(catch)} unit rows {got}, want the 8 guardians {want_catch}')
    hold = steps.get((0, 50), {})
    if str(hold.get('kind')) != 'hold' or int(hold.get('entry', 0)) != 177259:
        errors.append(f'leg 0 seq 50 = {hold.get("kind")!r} {hold.get("entry")!r}, want the pylon hold 177259')

    # 6. plan_clearance on the rows this file changes: what is left is the ring's own neighbours (8.3-9.8 yd, the class the
    # north pylon carries), never a closer or other finding.
    errs, _warns = PC.clearance(steps, units, 429, scope=PC.scope_rows((0, 29, 52)), neutral=DMW_NEUTRAL, stand_lane_yd=24.0)
    if not errs:
        errors.append('plan_clearance finds no error on leg 0 seqs 29-52, but the guardians stand 8.3-9.8 yd apart')
    for e in errs:
        m = re.search(r'(\d+\.\d+) yd', e)
        if m is None:
            errors.append(f'plan_clearance error without a distance: {e}')
        elif float(m.group(1)) < 8.0:
            errors.append(f'plan_clearance error closer than 8 yd: {e}')
        if not re.search(r'\b(11480|11483)\b', e):
            errors.append(f'plan_clearance error names another entry: {e}')

    # 7. The plan header and idempotence: a second run writes the same rows.
    text = open(path, encoding='utf-8').read()
    m = re.search(r'^-- dire_maul_west: map 429, (\d+) legs, (\d+) steps, (\d+) pull groups, (\d+) unit rows$', text, re.M)
    if m is None:
        errors.append('the migration has no plan header line (`-- dire_maul_west: map 429, N legs, N steps, N pull groups, N unit rows`)')
    else:
        want_h = (len({l for l, _q in steps}), len(steps), n_pull, len(units))
        got_h = tuple(int(x) for x in m.groups())
        if got_h != want_h:
            errors.append(f'the header says {got_h} legs/steps/pull groups/unit rows, the plan is {want_h}')
    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_PROTECTOR_TWO_LAPS_FIX = '2026_12_11_64_tortoisebots_plan_dire_maul_west_protector_two_laps.sql'
DMW_PROTECTOR_TWO_LAPS = {1: 600, 4: 600, 7: 600, 10: 600, 13: 540, 16: 540, 19: 540, 22: 540}
DMW_WALK_YD_S = 2.78   # a patroller's walk speed, the lap the plan's notes measure


def test_dire_maul_west_protector_two_laps():
    """The dmw-r6a-0538 live run: step 4's Protector stand pull held one lap of its lane (248 s) and paused, because the ring's
    four Protectors walk one edge apart and the second one's pass came while the party fought the first. Every Protector stand
    pull may now wait two laps before it pauses, so the rows' timeout_s must allow it (the gate caps its wait at the row's
    timeout_s): the outer ring's four 600 s, the inner ring's four 540 s. Checks the eight rows' timeout_s and nothing else
    changing, the counts, that each timeout_s covers two laps of its own lane and the plan's 600 s limit, the header and
    idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_PROTECTOR_TWO_LAPS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_PROTECTOR_TWO_LAPS_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'protector_two_laps', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The eight rows: timeout_s only, keyed by the plan, leg 0, seq, kind pull and entries 11459.
    for seq, timeout in sorted(DMW_PROTECTOR_TWO_LAPS.items()):
        row = steps.get((0, seq))
        was = before_steps.get((0, seq))
        if row is None or was is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        if str(row['kind']) != 'pull' or str(row['entries']) != '11459':
            errors.append(f'leg 0 seq {seq} is {row["kind"]} {row["entries"]!r}, want the Protector pull')
        if int(row['timeout_s']) != timeout:
            errors.append(f'leg 0 seq {seq} has timeout_s {row["timeout_s"]}, want {timeout}')
        if {k: v for k, v in row.items() if k != 'timeout_s'} != {k: v for k, v in was.items() if k != 'timeout_s'}:
            errors.append(f'leg 0 seq {seq} changes more than its timeout_s')

    # 2. Every other step row and every unit row is unchanged; the plan keeps its counts.
    for key, row in before_steps.items():
        if key[0] == 0 and key[1] in DMW_PROTECTOR_TWO_LAPS:
            continue
        if steps.get(key) != row:
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches the eight Protector rows only')
    if sorted(map(str, before_units)) != sorted(map(str, units)):
        errors.append('a unit row changed, but the migration writes step rows only')
    n_pull = sum(1 for r in steps.values() if r['kind'] == 'pull')
    if (len(steps), n_pull, len(units)) != (497, 89, 272):
        errors.append(f'the plan is {len(steps)} steps, {n_pull} pull groups, {len(units)} unit rows (want 497, 89, 272)')

    # 3. Each timeout_s covers the two-lap wait of its own row's lane (2.4 laps + 10 s) and stays inside the plan's 600 s.
    spawns, paths = P.read_spawns(429)

    def pt(u):
        return (float(u['x']), float(u['y']), float(u['z']))

    def lap_s(guid):
        nodes = paths[next(s['path'] for s in spawns if s['guid'] == guid)]
        length = sum(math.dist(nodes[i][:2], nodes[(i + 1) % len(nodes)][:2]) for i in range(len(nodes)))
        return length / DMW_WALK_YD_S

    for seq, timeout in sorted(DMW_PROTECTOR_TWO_LAPS.items()):
        own = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == seq and int(u['entry']) == 11459]
        if not own:
            errors.append(f'leg 0 seq {seq} owns no 11459 unit row')
            continue
        for u in own:
            guids = [s['guid'] for s in spawns if s['entry'] == 11459 and math.dist((s['x'], s['y'], s['z']), pt(u)) <= 0.01]
            if len(guids) != 1:
                errors.append(f'leg 0 seq {seq} unit {u["idx"]} is on {len(guids)} Protector spawns, want 1')
                continue
            need = min(600.0, 2.4 * lap_s(guids[0]) + 10.0)
            if timeout + 1e-6 < need:
                errors.append(f'leg 0 seq {seq} timeout_s {timeout} is under the two-lap wait {need:.0f} s of Protector {guids[0]}')
            if timeout > 600:
                errors.append(f'leg 0 seq {seq} timeout_s {timeout} is past the plan limit 600')

    # 4. The count header and idempotence.
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in steps}), len(steps), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_UPPER_ROOM_STANDS_FIX = '2026_12_11_69_tortoisebots_plan_dire_maul_west_upper_room_stands.sql'
DMW_UPPER_ROOM_STANDS = {
    109: (117.0, 513.0, 29.0, 'pull group 21 stand (east of the x 104 corridor: 29.6 yd or more from group 20, 54 yd from the '
                              'leg-2 pack; dmw-full4-1450)'),
    111: (118.5, 490.0, 28.7, "pull group 20 stand (group 21's spot, 22.3-26.5 yd east of group 20; dmw-full4-1450)"),
}
DMW_UPPER_ROOM_PULLS = {110: 'pull group 21; stand pull from seq 109', 112: 'pull group 20; stand pull from seq 111'}


def test_dire_maul_west_upper_room_stands():
    """The dmw-full4-1450 live run (2026-12-11): step 110 (pull group 21) stood the party at 106.4 513.195, between groups 20
    and 21 and on the inner Spectre ring's east edge. The tank was at 39 % health 7 s into the fight and dead at 21 s; the fight's
    unit list grew to four and five (group 20's Skeletal Highborne 11476 and a second Sorcerer 11470), and the mage died to a third
    Sorcerer 16 yd off the leg-2 pack. dmw-full4-0856 and 2026_12_10_38 wiped at the same stand with the other pull order. The two
    stands move east of the x 104 corridor: group 21 is pulled from 117.0 513.0 (24.8-29.0 yd from its units, 29.6 yd or more from
    group 20) and group 20 from 118.5 490.0, group 21's spot once it is dead (22.3-26.5 yd from group 20's units). Checks the four
    rows, that nothing else moves, the two stands' distances, the plan header and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_UPPER_ROOM_STANDS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_UPPER_ROOM_STANDS_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The four rows: the two stands' points and comments, the two pull rows' comments only.
    for seq, (x, y, z, comment) in sorted(DMW_UPPER_ROOM_STANDS.items()):
        row, was = steps.get((0, seq)), before_steps.get((0, seq))
        if row is None or was is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (float(row['x']), float(row['y']), float(row['z']))
        if got != (x, y, z):
            errors.append(f'leg 0 seq {seq} stands at {got}, want {(x, y, z)}')
        if row['comment'] != comment:
            errors.append(f'leg 0 seq {seq} comment is {row["comment"]!r}')
        if {k: v for k, v in row.items() if k not in ('x', 'y', 'z', 'comment')} != \
                {k: v for k, v in was.items() if k not in ('x', 'y', 'z', 'comment')}:
            errors.append(f'leg 0 seq {seq} changes more than its point and comment')
    for seq, comment in sorted(DMW_UPPER_ROOM_PULLS.items()):
        row, was = steps.get((0, seq)), before_steps.get((0, seq))
        if row is None or was is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        if row['comment'] != comment:
            errors.append(f'leg 0 seq {seq} comment is {row["comment"]!r}')
        if {k: v for k, v in row.items() if k != 'comment'} != {k: v for k, v in was.items() if k != 'comment'}:
            errors.append(f'leg 0 seq {seq} changes more than its comment')

    # 2. Every other step row and every unit row is unchanged; the plan keeps its counts.
    touched = set(DMW_UPPER_ROOM_STANDS) | set(DMW_UPPER_ROOM_PULLS)
    for key in sorted(set(steps) | set(before_steps)):
        if key[0] == 0 and key[1] in touched:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 seqs 109-112 only')
    if sorted(map(str, before_units)) != sorted(map(str, units)):
        errors.append('a unit row changed, but the migration writes step rows only')
    n_pull = sum(1 for r in steps.values() if r['kind'] == 'pull')
    if (len(steps), n_pull, len(units)) != (497, 89, 272):
        errors.append(f'the plan is {len(steps)} steps, {n_pull} pull groups, {len(units)} unit rows (want 497, 89, 272)')

    # 3. The two stands' distances (2D), from the living spawns of the same floor. A spawn on another floor is out of reach:
    # plan_clearance's dz (8 yd) leaves the lower hall 33 yd below these stands out, so it is left out here too. A spawn pulled
    # by an earlier row is dead; the stand pull's own units are the fight, so they are left out as well.
    spawns, paths = P.read_spawns(429)
    owner, per_row = PC.owners_of(units, spawns, paths, 15.0)

    def living(seq, stand_z, own_rows):
        out = []
        for s in spawns:
            if s['guid'] >= PC.POOL_GUID or s['entry'] in DMW_NEUTRAL:
                continue
            if s['path'] and s['path'] in paths:
                continue   # a patrol lane, not a static pack
            o = owner.get(s['guid'])
            if o in own_rows or (o is not None and o <= (0, seq)):
                continue
            if abs(s['z'] - stand_z) > 8.0:
                continue
            out.append(s)
        return out

    for seq, limit, own_seqs in ((109, 24.0, (110,)), (111, 22.0, (110, 112))):
        x, y, z, _c = DMW_UPPER_ROOM_STANDS[seq]
        near = sorted((math.hypot(s['x'] - x, s['y'] - y), s['entry'], s['guid'])
                      for s in living(seq, z, {(0, q) for q in own_seqs}))
        for d, entry, guid in near[:3]:
            if d < limit:
                errors.append(f'the leg 0 seq {seq} stand is {d:.1f} yd from the living {entry} {guid} (want {limit:.0f} or more)')
    for seq, lead in ((110, 109), (112, 111)):
        x, y, _z, _c = DMW_UPPER_ROOM_STANDS[lead]
        row = steps[(0, seq)]
        d = math.hypot(float(row['x']) - x, float(row['y']) - y)
        if d > 30.0:
            errors.append(f'the leg 0 seq {seq} pull point is {d:.1f} yd from its stand seq {lead} (want 30 or less)')
    x, y, _z, _c = DMW_UPPER_ROOM_STANDS[109]
    for u in units:
        if int(u['leg']) != 0 or int(u['seq']) != 112:
            continue
        d = math.hypot(float(u['x']) - x, float(u['y']) - y)
        if d < 29.0:
            errors.append(f'group 20 unit {u["entry"]} at seq 112 is {d:.1f} yd from the seq 109 stand (want 29 or more)')

    # 4. plan_clearance on the rows this file changes: the non-lane error count does not rise and the group 20 finding is gone.
    kw = dict(neutral=DMW_NEUTRAL, stand_lane_yd=24.0)
    errs, _warns = PC.clearance(steps, units, 429, scope=PC.scope_rows((0, 107, 113)), **kw)
    was_errs, _was_warns = PC.clearance(before_steps, before_units, 429, scope=PC.scope_rows((0, 107, 113)), **kw)
    now = [e for e in errs if 'lane' not in e]
    was = [e for e in was_errs if 'lane' not in e]
    if len(now) > len(was):
        errors.append(f'plan_clearance finds {len(now)} non-lane errors on leg 0 seqs 107-113, up from {len(was)}')
        errors.extend(now[:5])
    if any('seq 109 stand' in e and '11476 20300103' in e for e in errs):
        errors.append("plan_clearance still finds group 20's living 11476 20300103 close to the seq 109 stand")

    # 5. The count header and idempotence.
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in steps}), len(steps), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_STAND_LANES_FIX = '2026_12_11_70_tortoisebots_plan_dire_maul_west_stand_lanes.sql'
DMW_STAND_LANES = {
    109: (76.5, 464.0, 28.6, 'pull group 21 stand (west of group 20: 26.2 yd from lane 803001520, 26.3 yd from group 20; '
                              'the pull is 49.4 yd)'),
    111: (70.0, 487.5, 28.6, 'pull group 20 stand (22.5-26.8 yd from group 20, 33.5 yd from every lane, 33.6 yd from '
                              '14361 20300876)'),
}
DMW_STAND_LANES_OWN = {109: 110, 111: 112}   # the pull row whose units the stand's own rule exempts
DMW_STAND_STANDOFF_YD = 25.0                 # every living pack, every living lane and every 14361


def test_dire_maul_west_stand_lanes():
    """The round-8 review (2026-12-11): the seq 109 stand of 2026_12_11_69 (117.0 513.0) lay 0.9-2.1 yd from the gallery
    patrol lanes 800843110/800843200/800843220/803001490, and its seq 111 stand (118.5 490.0) 0.5-1.3 yd from the same four and
    15.1 yd from the friendly Shen'dralar Wisp 14361 20300876. Groups 20 (x 92-96) and 21 (x 116-122) stand 20.7 yd apart with
    only the x 103-109 lane bundle between them, so their 25 yd circles meet on the lanes: no point of the hall floor is 25 yd
    from group 20 and every lane and still in the tank's shot of group 21. Both stands move into the open hall west of the
    packs. Checks the two rows, that nothing else moves, both stands against every living pack AND every living patrol lane
    (plan_clearance's own liveness and distance code), the 14361 standoff, the helper's stand findings, the count header and
    idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_STAND_LANES_FIX)
    if not os.path.exists(path):
        return [f'{DMW_STAND_LANES_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The two stands: point and comment only.
    for seq, (x, y, z, comment) in sorted(DMW_STAND_LANES.items()):
        row, was = steps.get((0, seq)), before_steps.get((0, seq))
        if row is None or was is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (float(row['x']), float(row['y']), float(row['z']))
        if got != (x, y, z):
            errors.append(f'leg 0 seq {seq} stands at {got}, want {(x, y, z)}')
        if row['comment'] != comment:
            errors.append(f'leg 0 seq {seq} comment is {row["comment"]!r}')
        if {k: v for k, v in row.items() if k not in ('x', 'y', 'z', 'comment')} != \
                {k: v for k, v in was.items() if k not in ('x', 'y', 'z', 'comment')}:
            errors.append(f'leg 0 seq {seq} changes more than its point and comment')

    # 2. Every other step row and every unit row is unchanged; the plan keeps its counts.
    touched = set(DMW_STAND_LANES)
    for key in sorted(set(steps) | set(before_steps)):
        if key[0] == 0 and key[1] in touched:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration touches leg 0 seqs 109 and 111 only')
    if sorted(map(str, before_units)) != sorted(map(str, units)):
        errors.append('a unit row changed, but the migration writes step rows only')
    n_pull = sum(1 for r in steps.values() if r['kind'] == 'pull')
    if (len(steps), n_pull, len(units)) != (497, 89, 272):
        errors.append(f'the plan is {len(steps)} steps, {n_pull} pull groups, {len(units)} unit rows (want 497, 89, 272)')

    # 3. Both stands against every living pack and every living patrol lane at their row: the helper reports a stand finding for
    #    every living pack and lane when its thresholds are wide, with the same liveness and the same distances the stand rule uses.
    findings = PC.clearance_findings(steps, units, 429, neutral=DMW_NEUTRAL, stand_yd=1e6, stand_lane_yd=1e6,
                                     scope=PC.scope_rows((0, 107, 113)))
    for seq in sorted(DMW_STAND_LANES):
        own = DMW_STAND_LANES_OWN[seq]
        stand = [f for f in findings if f.what == 'stand' and f.seq == seq]
        packs = sorted((f.yd, f.ident) for f in stand if f.kind == 'pack')
        lanes = sorted((f.yd, f.ident) for f in stand if f.kind == 'lane')
        if not packs:
            errors.append(f'the leg 0 seq {seq} stand reports no living pack')
        if not lanes:
            errors.append(f'the leg 0 seq {seq} stand reports no living lane')
        for d, ident in packs:
            if d < DMW_STAND_STANDOFF_YD:
                errors.append(f'the leg 0 seq {seq} stand is {d:.1f} yd from a living pack ({ident}), want '
                              f'{DMW_STAND_STANDOFF_YD:.0f} or more (the pull row is {own})')
        for d, ident in lanes:
            if d < DMW_STAND_STANDOFF_YD:
                errors.append(f'the leg 0 seq {seq} stand is {d:.1f} yd from the living lane {ident}, want '
                              f'{DMW_STAND_STANDOFF_YD:.0f} or more')

    # 4. Every friendly Shen'dralar Wisp 14361 on the hall floor stands 25 yd or more off both stands.
    spawns, _paths = P.read_spawns(429)
    for seq, (x, y, z, _comment) in sorted(DMW_STAND_LANES.items()):
        for s in spawns:
            if s['entry'] != 14361 or abs(s['z'] - z) > 8.0:
                continue
            d = math.hypot(s['x'] - x, s['y'] - y)
            if d < DMW_STAND_STANDOFF_YD:
                errors.append(f'the leg 0 seq {seq} stand is {d:.1f} yd from the living 14361 {s["guid"]}, want '
                              f'{DMW_STAND_STANDOFF_YD:.0f} or more')

    # 5. plan_clearance on the rows this file changes (the plan test's 24 yd lane standoff): no stand error on either row.
    errs, _warns = PC.clearance(steps, units, 429, neutral=DMW_NEUTRAL, stand_lane_yd=24.0, scope=PC.scope_rows((0, 107, 113)))
    for e in errs:
        if 'seq 109 stand' in e or 'seq 111 stand' in e:
            errors.append(f'plan_clearance still finds a stand error: {e}')

    # 6. The count header and idempotence.
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in steps}), len(steps), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_SPECTRE_CAMP_FIX = '2026_12_11_72_tortoisebots_plan_dire_maul_west_spectre_camp.sql'
DMW_SPECTRE_CAMP = (100.0, 538.9, 29.2)
DMW_CAMP_MAX_X = 103.33   # the camp stands west of this x: the core updates creatures only in the 66.67 yd cells within
                          # Visibility.Distance.Instances (170) of a player, so a camp east of it freezes the ring's west leg (x < -66.67)
DMW_GALLERY_LANES = {800843110: 20084311, 800843200: 20084320, 800843220: 20084322, 803001490: 20300149,
                     800843140: 20084314, 803001500: 20300150, 803001510: 20300151, 803001520: 20300152}
DMW_GALLERY_INNER = {800843140, 803001500, 803001510, 803001520}
DMW_SPECTRE_SWEEP = {110: 800843140, 112: 803001500, 115: 803001510, 117: 803001520,
                     120: 803001490, 122: 800843200, 125: 800843220, 127: 800843110}
DMW_SPECTRE_ROWS = {
    109: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    110: ('pull', 105.613, 531.056, 28.602, 5.5, 25, 8192, 0, '11473'),
    111: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    112: ('pull', 105.905, 400.449, 28.601, 5.5, 25, 8192, 0, '11473'),
    113: ('rest', 100.0, 538.9, 29.2, 0.0, 0, 1048576, 0, ''),
    114: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    115: ('pull', -80.695, 400.128, 28.601, 5.5, 25, 8192, 0, '11473'),
    116: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    117: ('pull', -76.115, 536.42, 28.602, 5.5, 25, 8192, 0, '11473'),
    118: ('rest', 100.0, 538.9, 29.2, 0.0, 0, 1048576, 0, ''),
    119: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    120: ('pull', 119.786, 407.491, 28.601, 5.5, 25, 8192, 0, '11473'),
    121: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    122: ('pull', -72.377, 388.903, 27.989, 5.5, 25, 8192, 0, '11473'),
    123: ('rest', 100.0, 538.9, 29.2, 0.0, 0, 1048576, 0, ''),
    124: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    125: ('pull', -88.402, 556.496, 28.603, 5.5, 25, 8192, 0, '11473'),
    126: ('move', 100.0, 538.9, 29.2, 0.0, 0, 0, 0, ''),
    127: ('pull', 36.12, 556.748, 28.605, 5.5, 25, 8192, 0, '11473'),
    128: ('rest', 100.0, 538.9, 29.2, 0.0, 0, 1048576, 0, ''),
    129: ('move', 119.5, 514.2, 29.1, 0.0, 0, 0, 0, ''),
    130: ('pull', 119.98, 487.42, 28.6, 5.0, 30, 8192, 0, '11469,14398,11470'),
    131: ('rest', 119.5, 514.2, 29.1, 0.0, 0, 1048576, 0, ''),
    132: ('move', 120.0, 500.0, 29.2, 0.0, 0, 0, 0, ''),
    133: ('pull', 94.73, 487.19, 28.6, 5.4, 30, 8192, 0, '11477,11469,11470,11476,14398'),
    134: ('rest', 120.0, 500.0, 29.2, 0.0, 0, 1048576, 0, ''),
}
DMW_SPECTRE_STAND = {129: 130, 132: 133}   # the stand row and the pull row whose units the stand's own rule exempts
DMW_SPECTRE_GROUP_PULLS = {130: 110, 133: 112}   # the rewritten group 21/20 pulls and the r7 rows they keep
DMW_SPECTRE_RETIRED = {(117.0, 513.0), (118.5, 490.0), (76.5, 464.0), (70.0, 487.5)}   # the round-8 / round-8b stands
DMW_STAND_SHOT_YD = (22.0, 32.0)           # a stand pull's own units stay out of melee but inside the tank's shot


def test_dire_maul_west_spectre_camp():
    """The dmw-full4-1450 wipe and the round-8 / 8b stand reviews (2026-12-11, round 9): the eight Eldreth Spectres 11473 walk two
    rings round the upper hall's gallery (outer lanes 800843110/800843200/800843220/803001490, inner
    800843140/803001500/803001510/803001520, all counter-clockwise), north up the east gallery right through pull groups 21
    (outer, 0-3 yd) and 20 (inner, 8-13 yd) and then west along the north hall, so every gallery point is 0-15 yd from a lane and
    no 25 yd stand exists while they live. Round 8's stands sat on the outer lanes (0.5-2.1 yd) and round 8b's (76.5 464.0 /
    70.0 487.5) off the gallery, 23.7 yd from group 20 and 0.8-2.2 yd from the inner lanes. The Spectres are killed first, from one
    camp at 100.0 538.9 29.2 on the leg-2 walk line: the inner lanes pass 5.5-9.0 yd off and the outer 17.5-17.8 yd, every living
    pack is 25.4 yd or more, and the camp's x keeps the whole ring updating. Eight stand pulls at the Spectres' own spawns, one
    lane each, then groups 21 and 20 from stands with every lane dead. Checks the rows, the sweep pulls' spawns, the helper's own
    liveness (owners_of and lane ends), the camp's distances, the stands, the walks, plan_clearance's error classes, the count
    header and idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_SPECTRE_CAMP_FIX)
    if not os.path.exists(path):
        return [f'{DMW_SPECTRE_CAMP_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    r7_steps, _r7_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'upper_room_stands', 'stand_lanes', 'spectre_camp', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def pt(seq):
        r = steps[(0, seq)]
        return (float(r['x']), float(r['y']), float(r['z']))

    # 1. Rows 109-134 as the migration writes them, the two group pulls as the r7 file left them, and old 113-164 at 135-186.
    for seq, (kind, x, y, z, radius, param, flags, timeout, entries) in sorted(DMW_SPECTRE_ROWS.items()):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (row['kind'], float(row['x']), float(row['y']), float(row['z']), float(row['radius']), int(row['param']),
               int(row['flags']), int(row['timeout_s']), row['entries'])
        want = (kind, float(x), float(y), float(z), float(radius), param, flags, timeout, entries)
        if got != want:
            errors.append(f'leg 0 seq {seq} is {got}, want {want}')
    for seq, old in sorted(DMW_SPECTRE_GROUP_PULLS.items()):
        row, was = steps.get((0, seq)), r7_steps.get((0, old))
        if row is None or was is None:
            continue   # the row check above already reported the missing seq
        diff = {k: (row[k], was[k]) for k in row if k not in ('seq', 'comment') and row[k] != was[k]}
        if diff:
            errors.append(f'leg 0 seq {seq} differs from the r7 seq {old} in {diff}')
    for seq in range(135, 187):
        row, was = steps.get((0, seq)), before_steps.get((0, seq - 22))
        if row is None or was is None:
            errors.append(f'leg 0 seq {seq} or the old seq {seq - 22} is missing')
            continue
        diff = {k: (row[k], was[k]) for k in row if k != 'seq' and row[k] != was[k]}
        if diff:
            errors.append(f'leg 0 seq {seq} differs from the old seq {seq - 22} in {diff}')
    for key in sorted(set(steps) | set(before_steps)):
        if key[0] == 0 and key[1] >= 109:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration rewrites leg 0 seq 109 and on only')
    kept = lambda us: sorted(str(u) for u in us if not (int(u['leg']) == 0 and int(u['seq']) >= 109))
    if kept(before_units) != kept(units):
        errors.append('a unit row outside leg 0 seq 109 and on changed')
    for key, row in sorted(steps.items()):
        if key[0] == 0 and (float(row['x']), float(row['y'])) in DMW_SPECTRE_RETIRED:
            errors.append(f'leg 0 seq {key[1]} still stands at the retired r8/r8b point {float(row["x"]):g} {float(row["y"]):g}')

    # 2. The eight sweep rows: a plain move at the camp right before each (the runner's StandPullStand), one unit row on a DB
    #    11473 spawn whose lane is that row's gallery lane, eight different spawns, and no other 11473 spawn inside the radius.
    spawns, paths = P.read_spawns(429)
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    owner, per_row = PC.owners_of(units, sn, paths, 15.0)
    own_spawns = {}
    for seq, lane in sorted(DMW_SPECTRE_SWEEP.items()):
        prev = steps.get((0, seq - 1))
        if prev is None or prev['kind'] != 'move' or (float(prev['x']), float(prev['y']), float(prev['z'])) != DMW_SPECTRE_CAMP:
            errors.append(f'leg 0 seq {seq}: the row before it is not a plain move at the camp (the pull runs as a stand pull)')
        urows = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == seq]
        if len(urows) != 1:
            errors.append(f'leg 0 seq {seq} owns {len(urows)} unit rows, not one')
            continue
        u = urows[0]
        cand = [s for s in sn if s['entry'] == 11473 and abs(s['x'] - float(u['x'])) <= 0.6 and abs(s['y'] - float(u['y'])) <= 0.6
                and abs(s['z'] - float(u['z'])) <= 8.0]
        if not cand:
            errors.append(f'leg 0 seq {seq}: its unit row stands on no DB 11473 spawn')
            continue
        spawn = cand[0]
        own_spawns[seq] = spawn['guid']
        if spawn['path'] != lane or DMW_GALLERY_LANES.get(lane) != spawn['guid']:
            errors.append(f'leg 0 seq {seq}: its spawn {spawn["guid"]} walks lane {spawn["path"]}, want {lane}')
        row = steps[(0, seq)]
        for s in sn:
            if s['entry'] != 11473 or s['guid'] == spawn['guid']:
                continue
            d = math.hypot(s['x'] - float(row['x']), s['y'] - float(row['y']))
            if d < 5.5:
                errors.append(f'leg 0 seq {seq}: the other 11473 spawn {s["guid"]} lies {d:.1f} yd inside the 5.5 yd radius')
    if len(own_spawns) != 8 or len(set(own_spawns.values())) != 8:
        errors.append(f'the sweep rows own {sorted(own_spawns.values())}, not eight different spawns')

    # 3. Liveness: the helper's own owners and lane ends (DMW_NEUTRAL left out, the same dz 8). Every gallery lane dies at or before
    #    (0, 127); at every sweep row the camp is 25 yd or more from every living pack, and every living lane within 25 yd of it is
    #    one of the eight (a lane's patroller may still be walking in during its own gap). Each of the eight passes the camp within
    #    18 yd (inner within 10), so the tank's shot reaches it.
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    lane_end = {}
    for s in sn:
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

    for lane in sorted(DMW_GALLERY_LANES):
        end = lane_end.get(lane)
        if end is None or end > (0, 127):
            errors.append(f'the gallery lane {lane} dies at {end}, after (0, 127)')
    packs = [s for s in sn if not s['path'] or s['path'] not in paths]
    for seq in sorted(DMW_SPECTRE_SWEEP):
        q = (0, seq)
        for s in packs:
            if not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z((s['x'], s['y'], s['z']), DMW_SPECTRE_CAMP, DMW_SPECTRE_CAMP, 8.0)
            if d < 25.0:
                errors.append(f'leg 0 seq {seq}: the camp is {d:.1f} yd from the living {s["entry"]} {s["guid"]} (want 25 or more)')
        for pid, lsegs in lane_segs.items():
            if pid in DMW_GALLERY_LANES or not alive(lane_end.get(pid), q):
                continue
            d = min(PC._seg_point_z(DMW_SPECTRE_CAMP, a, b, 8.0) for a, b in lsegs)
            if d < 25.0:
                errors.append(f'leg 0 seq {seq}: the camp is {d:.1f} yd from the living lane {pid} (want 25 or more)')
    for lane, lsegs in sorted(lane_segs.items()):
        if lane not in DMW_GALLERY_LANES:
            continue
        d = min(PC._seg_point_z(DMW_SPECTRE_CAMP, a, b, 8.0) for a, b in lsegs)
        limit = 10.0 if lane in DMW_GALLERY_INNER else 18.0
        if d > limit:
            errors.append(f'the gallery lane {lane} passes {d:.1f} yd from the camp (want {limit:.0f} or less)')
    if DMW_SPECTRE_CAMP[0] >= DMW_CAMP_MAX_X:
        errors.append(f'the camp stands at x {DMW_SPECTRE_CAMP[0]}, east of {DMW_CAMP_MAX_X}: the ring freezes')

    # 4. The two stands: every living pack except the stand's own pull units 25 yd or more off, its own units inside the shot band,
    #    and no living lane within 25 yd.
    for stand_seq, pull_seq in sorted(DMW_SPECTRE_STAND.items()):
        q, p = (0, stand_seq), pt(stand_seq)
        own = set(per_row.get((0, pull_seq), ()))
        for s in packs:
            if not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z((s['x'], s['y'], s['z']), p, p, 8.0)
            if s['guid'] in own:
                if not DMW_STAND_SHOT_YD[0] <= d <= DMW_STAND_SHOT_YD[1]:
                    errors.append(f'the leg 0 seq {stand_seq} stand is {d:.1f} yd from its own {s["entry"]} {s["guid"]} (want '
                                  f'{DMW_STAND_SHOT_YD[0]:.0f}-{DMW_STAND_SHOT_YD[1]:.0f})')
            elif d < 25.0:
                errors.append(f'the leg 0 seq {stand_seq} stand is {d:.1f} yd from the living {s["entry"]} {s["guid"]} (want 25 or more)')
        for pid, lsegs in lane_segs.items():
            if not alive(lane_end.get(pid), q):
                continue
            d = min(PC._seg_point_z(p, a, b, 8.0) for a, b in lsegs)
            if d < 25.0:
                errors.append(f'the leg 0 seq {stand_seq} stand is {d:.1f} yd from the living lane {pid} (want 25 or more)')

    # 5. The walks on the real route, straight (the helper's own default): every living pack 15 yd or more off (the next stand
    #    pull's own units left out), and after seq 127 no living lane within 10 yd of a leg 0 walk up to seq 139.
    def near_packs(a, b, q, skip=()):
        out = []
        for s in packs:
            if s['guid'] in skip or not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z((s['x'], s['y'], s['z']), a, b, 8.0)
            if d < 1e8:
                out.append((d, s))
        return sorted(out, key=lambda t: t[0])

    for start, end, own_seq in ((108, 109, 110), (109, 129, 130), (129, 132, 133), (132, 135, 140)):
        near = near_packs(pt(start), pt(end), (0, end), set(per_row.get((0, own_seq), ())))
        if near and near[0][0] < 15.0:
            errors.append(f'the leg 0 walk seq {start} -> {end} passes {near[0][0]:.1f} yd from the living {near[0][1]["entry"]} '
                          f'{near[0][1]["guid"]} (want 15 or more)')
    for seq in range(129, 140):
        if (0, seq) not in steps or steps[(0, seq)]['kind'] != 'move':
            continue
        a, b = pt(seq - 1), pt(seq)
        for pid, lsegs in lane_segs.items():
            if not alive(lane_end.get(pid), (0, seq)):
                continue
            d = min(PC._seg_seg(a, b, c, e, 8.0, 10.0) for c, e in lsegs)
            if d < 10.0:
                errors.append(f'the leg 0 walk seq {seq} passes {d:.1f} yd from the living lane {pid} (want 10 or more)')

    # 6. plan_clearance on the rewritten rows: every error is a documented class, and the six known ones are the four lanes of
    #    seq 108 (the ramp arriving into the camp) and the two joiners of seq 140 (the unchanged pylon N pair).
    findings = PC.clearance_findings(steps, units, 429, neutral=DMW_NEUTRAL, stand_lane_yd=24.0,
                                     scope=PC.scope_rows((0, 107, 140)))
    known = set()
    for f in findings:
        if f.level != 'error':
            continue
        if f.kind == 'lane' and f.ident in DMW_GALLERY_LANES and 109 <= f.seq <= 128 and f.what in ('stand', 'walk', 'rest'):
            continue   # a: a sweep row and its camp, while its lanes live
        if f.what == 'walk into pull' and f.seq in DMW_SPECTRE_SWEEP:
            continue   # b: the past-cap walk to a stand pull's spawn, never taken (the row pauses)
        if f.kind == 'join' and f.seq in DMW_SPECTRE_SWEEP:
            continue   # c: measured at the spawn; the fight is at the camp
        if f.what == 'walk' and 111 <= f.seq <= 129:
            continue   # d: the walk back from a sweep pull's point, the same past-cap route
        if f.seq == 108 and f.what == 'walk' and f.kind == 'lane' and f.ident in {800843110, 800843200, 800843220, 803001490}:
            known.add(('lane', f.ident))
            continue
        if f.seq == 140 and f.kind == 'join' and f.ident in {20084220, 20084242}:
            known.add(('join', f.ident))
            continue
        errors.append(f'plan_clearance reports an error outside the documented classes: {f.text}')
    if len(known) != 6:
        errors.append(f'the six known plan_clearance errors are {sorted(known)}, not the four lanes of seq 108 and the two '
                      'joiners of seq 140')

    # 7. The plan keeps its counts, and the count header and idempotence hold.
    n_pull = sum(1 for r in steps.values() if r['kind'] == 'pull')
    if (len(steps), n_pull, len(units)) != (519, 97, 280):
        errors.append(f'the plan is {len(steps)} steps, {n_pull} pull groups, {len(units)} unit rows (want 519, 97, 280)')
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in steps}), len(steps), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_GROUP29_REST_STAND_FIX = '2026_12_11_75_tortoisebots_plan_dire_maul_west_group29_rest_stand.sql'
DMW_GROUP29_REST = (72.0, 450.0, -3.518)
DMW_GROUP29_STAND = (87.0, 441.0, -3.518)
DMW_GROUP29_PULL = 104
DMW_GROUP29_ROWS = {
    102: ('rest', 72.0, 450.0, -3.518, 0.0, 0, 1048576, 0, '',
          'rest to the full lines before pull group 29: 32.7 yd from the nearest Eldreth ghost (at 79.6 451.4 a wandering Spirit '
          '11472 killed the resting priest, dmw-r9a-1942)'),
    103: ('move', 87.0, 441.0, -3.518, 0.0, 0, 0, 0, '',
          'pull group 29 stand: only Spirit 20300088 in shot (27.9 yd); the other ghosts 32.7 yd or more, group 28 32.1 yd or '
          'more (from 84.985 449.762 the stand pull drew all four, dmw-r9a-1942)'),
}
DMW_GROUP29_OWN_GHOST = 20300088    # the one group 29 spawn inside the stand's 30 yd shot (27.9 yd); its pack mates stand 11.9-12.8 yd from it
DMW_GROUP29_SHOT_YD = 30.0          # one living hostile inside this at the stand: the pull opens on one ghost
DMW_GROUP29_HOSTILE_YD = 32.0       # every other living hostile unit stands this far off the rest and the stand (wander included)
DMW_GROUP29_LANE_YD = 25.0          # and every living patrol lane


def test_dire_maul_west_group29_rest_stand():
    """The dmw-r9a-1942 run (2026-12-11, level 58, leg 0): group 29 is four Eldreth ghosts, all random wanderers (movetype 1:
    Phantasm 11475 20300086 at 95.7 472.5, Spirits 11472 20300087 at 103.3 475.4 and 20300088 at 104.2 462.9, Apparition 11471
    20300089 at 115.8 465.8; the spawn lists carry no wander radius). In round 1 a Spirit 11472 killed the resting priest at
    80.8 451.6 before the party reached the stand: the outer ghosts stand 26.6-27.2 yd from the old rest 79.628 451.385, so a
    wanderer reached it. Rounds 2-3 pulled from the old stand 84.985 449.762 (23.3 yd from 20300088, its pack mates 8-13 yd
    apart) and drew all four, healer first, 0 kills. The rest moves to 72.0 450.0 (32.7 yd from the nearest ghost, every living
    lane 81.9 yd or more) and the stand to 87.0 441.0, where 20300088 is the only living hostile inside 30 yd (27.9) and every
    other living hostile unit and lane stands 32.0 / 25.0 yd or more off, so the stand pull opens on one ghost. Checks the two
    rows, that the pull row and every other step and unit row stay, the liveness distances with the helper's own owners, the
    walks, plan_clearance's errors, the count header and idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_GROUP29_REST_STAND_FIX)
    if not os.path.exists(path):
        return [f'{DMW_GROUP29_REST_STAND_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    steps, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before_steps, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'group29_rest_stand', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    def pt(seq):
        r = steps[(0, seq)]
        return (float(r['x']), float(r['y']), float(r['z']))

    # 1. The rest and the stand exactly as the migration writes them, the pull row untouched, and every other step and unit row
    #    equal to the plan before it.
    for seq, (kind, x, y, z, radius, param, flags, timeout, entries, comment) in sorted(DMW_GROUP29_ROWS.items()):
        row = steps.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (row['kind'], float(row['x']), float(row['y']), float(row['z']), float(row['radius']), int(row['param']),
               int(row['flags']), int(row['timeout_s']), row['entries'])
        want = (kind, float(x), float(y), float(z), float(radius), param, flags, timeout, entries)
        if got != want:
            errors.append(f'leg 0 seq {seq} is {got}, want {want}')
        if row['comment'] != comment:
            errors.append(f'leg 0 seq {seq} comment is {row["comment"]!r}, want {comment!r}')
        was = before_steps.get((0, seq))
        if was is not None and {k: v for k, v in row.items() if k not in ('x', 'y', 'z', 'comment')} != \
                {k: v for k, v in was.items() if k not in ('x', 'y', 'z', 'comment')}:
            errors.append(f'leg 0 seq {seq} changes more than its point and comment')
    touched = set(DMW_GROUP29_ROWS)
    for key in sorted(set(steps) | set(before_steps)):
        if key[0] == 0 and key[1] in touched:
            continue
        if steps.get(key) != before_steps.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration moves leg 0 seq 102 and 103 only')
    if sorted(map(str, before_units)) != sorted(map(str, units)):
        errors.append('a unit row changed, but the migration writes step rows only')
    n_pull = sum(1 for r in steps.values() if r['kind'] == 'pull')
    if (len(steps), n_pull, len(units)) != (519, 97, 280):
        errors.append(f'the plan is {len(steps)} steps, {n_pull} pull groups, {len(units)} unit rows (want 519, 97, 280)')

    # 2. Liveness with the helper's own owners and lane ends (DMW_NEUTRAL left out, the same dz 8). A spawn pulled at (0, 104) is
    #    alive at every row before it, so the rest is judged at (0, 102) and the stand and its walks at (0, 103).
    spawns, paths = P.read_spawns(429)
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    owner, per_row = PC.owners_of(units, sn, paths, 15.0)
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    lane_end = {}
    for s in sn:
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

    def unit_spot(s):
        return (s['x'], s['y'], s['z'])

    # a. The rest: every living hostile unit 32 yd or more, every living lane 25 yd or more.
    q_rest = (0, 102)
    for s in sn:
        if not alive(owner.get(s['guid']), q_rest):
            continue
        d = PC._seg_point_z(unit_spot(s), DMW_GROUP29_REST, DMW_GROUP29_REST, 8.0)
        if d < DMW_GROUP29_HOSTILE_YD:
            errors.append(f'the leg 0 seq 102 rest is {d:.1f} yd from the living {s["entry"]} {s["guid"]} (want '
                          f'{DMW_GROUP29_HOSTILE_YD:.0f} or more)')
    for pid, lsegs in lane_segs.items():
        if not alive(lane_end.get(pid), q_rest):
            continue
        d = min(PC._seg_point_z(DMW_GROUP29_REST, a, b, 8.0) for a, b in lsegs)
        if d < DMW_GROUP29_LANE_YD:
            errors.append(f'the leg 0 seq 102 rest is {d:.1f} yd from the living lane {pid} (want {DMW_GROUP29_LANE_YD:.0f} '
                          'or more)')

    # b. The stand: exactly one living hostile inside 30 yd, a unit of the row's own pack (20300088, 27.9 yd); every other
    #    living hostile unit 32 yd or more (group 28's included), every living lane 25 yd or more.
    q_stand = (0, 103)
    own = set(per_row.get((0, DMW_GROUP29_PULL), ()))
    inside = []
    for s in sn:
        if not alive(owner.get(s['guid']), q_stand):
            continue
        d = PC._seg_point_z(unit_spot(s), DMW_GROUP29_STAND, DMW_GROUP29_STAND, 8.0)
        if d < DMW_GROUP29_SHOT_YD:
            inside.append((d, s))
        elif d < DMW_GROUP29_HOSTILE_YD:
            errors.append(f'the leg 0 seq 103 stand is {d:.1f} yd from the living {s["entry"]} {s["guid"]}, inside the '
                          f'{DMW_GROUP29_HOSTILE_YD:.0f} yd standoff and outside the shot')
    if len(inside) != 1:
        errors.append(f'the leg 0 seq 103 stand has {len(inside)} living hostile units inside {DMW_GROUP29_SHOT_YD:.0f} yd, '
                      f'want one: {[(round(d, 1), s["guid"]) for d, s in inside]}')
    elif inside[0][1]['guid'] not in own or inside[0][1]['guid'] != DMW_GROUP29_OWN_GHOST:
        errors.append(f'the leg 0 seq 103 stand\'s one ghost inside {DMW_GROUP29_SHOT_YD:.0f} yd is {inside[0][1]["guid"]}, '
                      f'want the pull row\'s own {DMW_GROUP29_OWN_GHOST}')
    elif abs(inside[0][0] - 27.9) > 0.15:
        errors.append(f'the leg 0 seq 103 stand is {inside[0][0]:.1f} yd from {DMW_GROUP29_OWN_GHOST}, want 27.9')
    for pid, lsegs in lane_segs.items():
        if not alive(lane_end.get(pid), q_stand):
            continue
        d = min(PC._seg_point_z(DMW_GROUP29_STAND, a, b, 8.0) for a, b in lsegs)
        if d < DMW_GROUP29_LANE_YD:
            errors.append(f'the leg 0 seq 103 stand is {d:.1f} yd from the living lane {pid} (want '
                          f'{DMW_GROUP29_LANE_YD:.0f} or more)')

    # c. The walks (0, 101) -> (0, 102) -> (0, 103): no living hostile unit within 25 yd of either segment.
    for start, end in ((101, 102), (102, 103)):
        a, b, q = pt(start), pt(end), (0, end)
        for s in sn:
            if not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z(unit_spot(s), a, b, 8.0)
            if d < DMW_GROUP29_LANE_YD:
                errors.append(f'the leg 0 walk seq {start} -> {end} passes {d:.1f} yd from the living {s["entry"]} '
                              f'{s["guid"]} (want {DMW_GROUP29_LANE_YD:.0f} or more)')

    # 3. plan_clearance on leg 0 seq 99-106: no error on the rest or the stand, and the other rows' error set is the one the plan
    #    had before the change.
    span = PC.scope_rows((0, 99, 106))
    errs, _warns = PC.clearance(steps, units, 429, neutral=DMW_NEUTRAL, scope=span)
    before_errs, _before_warns = PC.clearance(before_steps, before_units, 429, neutral=DMW_NEUTRAL, scope=span)
    moved = lambda texts: {t for t in texts if not re.match(r'leg 0 seq (?:102|103) ', t)}
    for e in errs:
        if re.match(r'leg 0 seq (?:102|103) ', e):
            errors.append(f'plan_clearance still reports the moved rows: {e}')
    if moved(errs) != moved(before_errs):
        errors.append(f'the changed rows carry other plan_clearance errors: {sorted(moved(errs) ^ moved(before_errs))}')
    print(f'    plan_clearance leg 0 seq 99-106: {len(errs)} errors after the change, {len(before_errs)} before')

    # 4. The count header and idempotence.
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in steps}), len(steps), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    once_rows, once_units = apply_migration(before_steps, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != steps or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_SPECTRE_LANE_POINTS_FIX = '2026_12_11_81_tortoisebots_plan_dire_maul_west_spectre_lane_points.sql'
# seq -> (lane, x, y, z, yd from the camp, comment): each sweep pull centred where its lane passes the camp, 31.1-33.7 yd from the
# nearest living pack and 25.4 yd on the straight camp -> point walk
DMW_SPECTRE_LANE_POINTS = {
    112: (803001500, 104.764, 533.630, 28.602, 7.1,
          'Eldreth Spectre 20300150 (inner lane 803001500), stand pull from the camp; centred where its lane passes the camp, 7.1 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
    115: (803001510, 105.539, 531.377, 28.601, 9.4,
          'Eldreth Spectre 20300151 (inner lane 803001510), stand pull from the camp; centred where its lane passes the camp, 9.4 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
    117: (803001520, 103.938, 530.885, 28.601, 9.0,
          'Eldreth Spectre 20300152 (inner lane 803001520), stand pull from the camp; centred where its lane passes the camp, 9.0 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
    120: (803001490, 118.556, 537.663, 28.601, 18.6,
          'Eldreth Spectre 20300149 (outer lane 803001490), stand pull from the camp; centred where its lane passes the camp, 18.6 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
    122: (800843200, 118.131, 537.016, 28.601, 18.2,
          'Eldreth Spectre 20084320 (outer lane 800843200), stand pull from the camp; centred where its lane passes the camp, 18.2 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
    125: (800843220, 118.772, 540.197, 28.605, 18.8,
          'Eldreth Spectre 20084322 (outer lane 800843220), stand pull from the camp; centred where its lane passes the camp, 18.8 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
    127: (800843110, 118.035, 538.464, 28.601, 18.0,
          'Eldreth Spectre 20084311 (outer lane 800843110), stand pull from the camp; centred where its lane passes the camp, 18.0 yd '
          'off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)'),
}
DMW_SPECTRE_LANE_POINT_YD = 0.5     # a point sits on its own lane
DMW_SPECTRE_LANE_CAMP_YD = 28.0     # and inside the tank's shot of a Spectre passing the camp
DMW_SPECTRE_LANE_PACK_YD = 30.0     # nothing living that the pull does not fight stands closer than this to a point
DMW_SPECTRE_LANE_WALK_YD = 25.0     # nor this close to the straight camp -> point walk
DMW_SPECTRE_LANE_OTHER_YD = 25.0    # nor any other living lane this close to a point
DMW_SPECTRE_LANE_BLOCK = (111, 129)  # the sweep's own rows and their walks back to the camp: the class-d span


def test_dire_maul_west_spectre_lane_points():
    """The dmw-r10a-2138 run (2026-12-11, level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1, segment 100-141): the eight sweep
    pulls of 2026_12_11_72 stood on the Spectres' own spawns, 66-229 yd from the camp, so seven rows paused after 559-656 s (the
    run lists a stand-pull row's patroller only within the row's radius + 60 yd of the row's point) and no Spectre died or walked
    into the camp in 75 min. Each of the seven points moves onto its own lane where the lane passes the camp, 7.1-18.8 yd off it:
    within 0.5 yd of the lane, inside 28 yd of the camp, 31.1-33.7 yd from the nearest living pack unit and 25.4 yd on the
    straight camp -> point walk, with no other living lane within 25 yd. Seq 110 and every unit row stay (a unit row keeps the
    Spectre's spawn, so the host still binds the row's own Spectre by spawn id). Checks the seven rows, the lane and camp
    distances, the liveness with the helper's own owners and lane ends, plan_clearance's errors against the sweep classes,
    the count header and idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_SPECTRE_LANE_POINTS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_SPECTRE_LANE_POINTS_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    before, before_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'spectre_lane_points', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The seven rows exactly as the migration writes them (the point, the pull shape and the comment); seq 110 and every other
    #    row and every unit row as the plan had them.
    for seq, (lane, x, y, z, _off, comment) in sorted(DMW_SPECTRE_LANE_POINTS.items()):
        row = rows.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (row['kind'], float(row['x']), float(row['y']), float(row['z']), float(row['radius']), int(row['param']),
               int(row['flags']), int(row['timeout_s']), row['entries'])
        want = ('pull', x, y, z, 5.5, 25, 8192, 0, '11473')
        if got != want:
            errors.append(f'leg 0 seq {seq} is {got}, want {want}')
        if row['comment'] != comment:
            errors.append(f'leg 0 seq {seq} comment is {row["comment"]!r}, want {comment!r}')
        was = before.get((0, seq))
        if was is not None and {k: v for k, v in row.items() if k not in ('x', 'y', 'z', 'comment')} != \
                {k: v for k, v in was.items() if k not in ('x', 'y', 'z', 'comment')}:
            errors.append(f'leg 0 seq {seq} changes more than its point and comment')
    for key in sorted(set(rows) | set(before)):
        if key[0] == 0 and key[1] in DMW_SPECTRE_LANE_POINTS:
            continue
        if rows.get(key) != before.get(key):
            errors.append(f'leg {key[0]} seq {key[1]} changed, but the migration moves the seven sweep points only')
    if sorted(map(str, before_units)) != sorted(map(str, units)):
        errors.append('a unit row changed, but the migration writes step rows only')
    n_pull = sum(1 for r in rows.values() if r['kind'] == 'pull')
    if (len(rows), n_pull, len(units)) != (519, 97, 280):
        errors.append(f'the plan is {len(rows)} steps, {n_pull} pull groups, {len(units)} unit rows (want 519, 97, 280)')

    # 2. Each point on its own lane and inside the camp's shot; its row's one unit row still on a DB 11473 spawn of that lane.
    spawns, paths = P.read_spawns(429)
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    for seq, (lane, _x, _y, _z, _off, _comment) in sorted(DMW_SPECTRE_LANE_POINTS.items()):
        row = rows.get((0, seq))
        if row is None:
            continue   # the row check above already reported the missing seq
        p = (float(row['x']), float(row['y']), float(row['z']))
        if lane not in paths:
            errors.append(f'the leg 0 seq {seq} lane {lane} has no path')
            continue
        d = min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[lane], closed=True))
        if d > DMW_SPECTRE_LANE_POINT_YD:
            errors.append(f'the leg 0 seq {seq} point is {d:.1f} yd from its lane {lane} (want '
                          f'{DMW_SPECTRE_LANE_POINT_YD:.1f} or less)')
        d = math.dist(p, DMW_SPECTRE_CAMP)
        if d > DMW_SPECTRE_LANE_CAMP_YD:
            errors.append(f'the leg 0 seq {seq} point is {d:.1f} yd from the camp (want {DMW_SPECTRE_LANE_CAMP_YD:.0f} or less)')
        urows = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == seq]
        if len(urows) != 1:
            errors.append(f'leg 0 seq {seq} owns {len(urows)} unit rows, not one')
            continue
        u = urows[0]
        cand = [s for s in sn if s['entry'] == 11473 and abs(s['x'] - float(u['x'])) <= 0.6 and abs(s['y'] - float(u['y'])) <= 0.6
                and abs(s['z'] - float(u['z'])) <= 8.0]
        if not cand:
            errors.append(f'leg 0 seq {seq}: its unit row stands on no DB 11473 spawn')
        elif cand[0]['path'] != lane or DMW_GALLERY_LANES.get(lane) != cand[0]['guid']:
            errors.append(f'leg 0 seq {seq}: its spawn {cand[0]["guid"]} walks lane {cand[0]["path"]}, want {lane}')

    # 3. Liveness with the helper's own owners and lane ends (DMW_NEUTRAL left out, the same dz 8) at each row's own step: every
    #    living pack unit 30 yd or more from the point and 25 yd or more from the straight camp -> point walk (the row's approach
    #    once its cap ends), and no living lane other than the eight gallery lanes within 25 yd of the point.
    owner, _per_row = PC.owners_of(units, sn, paths, 15.0)
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    lane_end = {}
    for s in sn:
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

    packs = [s for s in sn if not s['path'] or s['path'] not in paths]
    for seq, (lane, _x, _y, _z, _off, _comment) in sorted(DMW_SPECTRE_LANE_POINTS.items()):
        row = rows.get((0, seq))
        if row is None:
            continue
        q, p = (0, seq), (float(row['x']), float(row['y']), float(row['z']))
        for s in packs:
            if not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z((s['x'], s['y'], s['z']), p, p, 8.0)
            if d < DMW_SPECTRE_LANE_PACK_YD:
                errors.append(f'the leg 0 seq {seq} point is {d:.1f} yd from the living {s["entry"]} {s["guid"]} '
                              f'(want {DMW_SPECTRE_LANE_PACK_YD:.0f} or more)')
            d = PC._seg_point_z((s['x'], s['y'], s['z']), DMW_SPECTRE_CAMP, p, 8.0)
            if d < DMW_SPECTRE_LANE_WALK_YD:
                errors.append(f'the leg 0 seq {seq} camp -> point walk passes {d:.1f} yd from the living {s["entry"]} '
                              f'{s["guid"]} (want {DMW_SPECTRE_LANE_WALK_YD:.0f} or more)')
        for pid, lsegs in lane_segs.items():
            if pid in DMW_GALLERY_LANES or not alive(lane_end.get(pid), q):
                continue
            d = min(PC._seg_point_z(p, a, b, 8.0) for a, b in lsegs)
            if d < DMW_SPECTRE_LANE_OTHER_YD:
                errors.append(f'the leg 0 seq {seq} point is {d:.1f} yd from the living lane {pid} '
                              f'(want {DMW_SPECTRE_LANE_OTHER_YD:.0f} or more)')

    # 4. plan_clearance on leg 0 seq 107-140: every error inside the sweep block is one of the four documented sweep classes
    #    (a-c on the seven rows, d on their walks back), and the error set outside the block is the one the plan had before.
    findings = PC.clearance_findings(rows, units, 429, neutral=DMW_NEUTRAL, stand_lane_yd=24.0,
                                     scope=PC.scope_rows((0, 107, 140)))
    was = PC.clearance_findings(before, before_units, 429, neutral=DMW_NEUTRAL, stand_lane_yd=24.0,
                                scope=PC.scope_rows((0, 107, 140)))

    def in_block(f):
        return f.seq in DMW_SPECTRE_LANE_POINTS or DMW_SPECTRE_LANE_BLOCK[0] <= f.seq <= DMW_SPECTRE_LANE_BLOCK[1]

    def documented(f):
        if f.kind == 'lane' and f.ident in DMW_GALLERY_LANES and 109 <= f.seq <= 128 and f.what in ('stand', 'walk', 'rest'):
            return True   # a: the sweep block's rows and the camp itself, while the gallery lanes live
        if f.what == 'walk into pull' and f.seq in DMW_SPECTRE_LANE_POINTS:
            return True   # b: the row's approach walk, judged from outside the camp
        if f.kind == 'join' and f.seq in DMW_SPECTRE_LANE_POINTS:
            return True   # c: measured at the spawn; the fight is at the camp
        return f.what == 'walk' and DMW_SPECTRE_LANE_BLOCK[0] <= f.seq <= DMW_SPECTRE_LANE_BLOCK[1]   # d: the walks back
    after_err = [f for f in findings if f.level == 'error']
    before_err = [f for f in was if f.level == 'error']
    for f in after_err:
        if in_block(f) and not documented(f):
            errors.append(f'plan_clearance reports an error outside the documented sweep classes: {f.text}')
    other_after = {f.text for f in after_err if not in_block(f)}
    other_before = {f.text for f in before_err if not in_block(f)}
    if other_after != other_before:
        errors.append(f'the errors outside the sweep block changed: {sorted(other_after ^ other_before)}')
    print(f'    plan_clearance leg 0 seq 107-140: {len(after_err)} errors after the change, {len(before_err)} before '
          f'({sum(1 for f in after_err if in_block(f))} in the sweep block)')

    # 5. The count header and idempotence, from the plan before this file.
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in rows}), len(rows), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    once_rows, once_units = apply_migration(before, before_units, text, 'dire_maul_west')
    twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
    if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_rows != rows or sorted(map(str, once_units)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    return errors


DMW_FLOAT_SAFE_FIX = '2026_12_12_85_tortoisebots_plan_dire_maul_west_float_safe_relanding.sql'
# 2026_12_11_75 (the group 29 rest and stand) and 2026_12_11_81 (the seven Spectre lane points) key their UPDATEs on a bare float
# equality over the FLOAT columns `x`/`y`/`z`. MySQL compares a FLOAT column with a decimal literal in double precision, so
# `x = 105.905` matches no stored float (MySQL 8.0.46: `SELECT CAST(105.905 AS FLOAT) = 105.905` is 0, and the same for 84.985
# and -80.695). Neither file landed a row on the server, while the replay applies both, so the plan tests and plan_clearance
# validated points the server never loaded: the runs pulled group 29 from 85.0 449.8 and read the row 127 point at 36.120
# 557.748, 66.3 yd off the camp.
DMW_FLOAT_SAFE_SKIP = ('group29_rest_stand', 'spectre_lane_points')   # the server's state before DMW_FLOAT_SAFE_FIX
DMW_FLOAT_SAFE_ROWS = {   # seq -> (kind, x, y, z): the nine rows the file lands, with the values 75's and 81's SET clauses write
    102: ('rest', 72.000, 450.000, -3.518),
    103: ('move', 87.000, 441.000, -3.518),
    112: ('pull', 104.764, 533.630, 28.602),
    115: ('pull', 105.539, 531.377, 28.601),
    117: ('pull', 103.938, 530.885, 28.601),
    120: ('pull', 118.556, 537.663, 28.601),
    122: ('pull', 118.131, 537.016, 28.601),
    125: ('pull', 118.772, 540.197, 28.605),
    127: ('pull', 118.035, 538.464, 28.601),
}
DMW_FLOAT_SAFE_LEGACY = {   # the float-keyed migrations that matched no row, and why each may keep its key
    '2026_12_11_75_tortoisebots_plan_dire_maul_west_group29_rest_stand.sql':
        'x = 79.628 and 84.985 are FLOAT equalities that matched no row: never edit an applied file, 85 lands its rest and stand',
    '2026_12_11_81_tortoisebots_plan_dire_maul_west_spectre_lane_points.sql':
        'x = 105.905 / -80.695 / ... are FLOAT equalities that matched no row: never edit an applied file, 85 lands its points',
}
DMW_ELDRETH_GHOSTS = (11471, 11472, 11475)   # every group 29 and group 28 unit: Apparition, Spirit, Phantasm
DMW_FLOAT_SAFE_REST_YD = 30.0         # the rest is this far from every living Eldreth ghost (32.7 at the nearest)
DMW_FLOAT_SAFE_STAND_YD = 32.0        # the stand, from every living ghost but the one in shot (32.1 at the nearest)
DMW_FLOAT_SAFE_OWN_YD = (27.0, 30.0)  # Spirit 20300088, the pull row's own: inside the stand's 30 yd shot, out of its reach
DMW_FLOAT_SAFE_POINT_YD = 30.0        # a Spectre point, from every living pack unit (31.1 at the nearest)
DMW_FLOAT_SAFE_LANE_YD = 0.5          # and on its own lane
DMW_FLOAT_KEY = re.compile(r"`?(?:x|y|z|radius)`?\s*=\s*[-\d.]+$")   # a WHERE clause on a FLOAT column: matches no server row


def dmw_update_sets(path):
    """{seq: SET text} of the `ai_dungeon_step` UPDATEs in a migration: the text between SET and WHERE."""
    out = {}
    for stmt in _split_sql_statements(open(path, encoding='utf-8').read()):
        m = re.match(r"^UPDATE\s+`?ai_dungeon_step`?\s+SET\s+", stmt, re.I | re.S)
        if not m:
            continue
        parts = _split_outside(stmt[m.end():], r"\s+WHERE\s+")   # a quoted SET value may hold the word WHERE
        seq_m = re.search(r"`?seq`?\s*=\s*(\d+)", parts[1]) if len(parts) > 1 else None
        if seq_m:
            out[int(seq_m.group(1))] = parts[0].strip()
    return out


def test_dire_maul_west_float_safe_relanding():
    """Live runs dmw-r10a-2138 and dmw-r11a-0109 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): the group 29 stand pull
    opened with the tank at 85.0 449.8, the point 2026_12_11_75 replaces, and the row 127 status read "the pack's point is 66.3 yd
    off" with the tank at the camp, the distance to the old point 36.120 556.748 that 2026_12_11_81 replaces. Both files key their
    UPDATEs on a bare float equality over the FLOAT columns `x`/`y`/`z`; MySQL compares a FLOAT column with a decimal literal in
    double precision, so neither matched a row on the server while the replay applied them. This file writes the same nine SET
    clauses keyed by (plan, leg, seq, kind), which compare exactly. Checks: the overlay is unchanged, the server model (75 and 81
    skipped) is the plan the tests load, the rest and the stand and the seven points against the living packs with the helper's
    own owners and lane ends, plan_clearance identical on both models, no other migration keying a step row on a FLOAT equality,
    the count header and idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_FLOAT_SAFE_FIX)
    if not os.path.exists(path):
        return [f'{DMW_FLOAT_SAFE_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    overlay, overlay_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'float_safe_relanding', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    server, server_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10',) + DMW_FLOAT_SAFE_SKIP)
    errors = []
    n_pull = sum(1 for r in rows.values() if r['kind'] == 'pull')

    # 1. The overlay holds 75's and 81's values already: the file changes no row it replays.
    moved = [k for k in sorted(set(rows) | set(overlay)) if rows.get(k) != overlay.get(k)]
    if moved:
        errors.append(f'the migration changes the plan the overlay holds at leg {moved[0][0]} seq {moved[0][1]}')
    if sorted(map(str, overlay_units)) != sorted(map(str, units)):
        errors.append('the migration changes a unit row, but it writes step rows only')

    # 2. The server's real state (75 and 81 matched no row, this file applies) is the plan the tests load, and the nine rows hold
    #    exactly the values 75's and 81's SET clauses write.
    moved = [k for k in sorted(set(rows) | set(server)) if rows.get(k) != server.get(k)]
    if moved:
        errors.append(f'the server would hold leg {moved[0][0]} seq {moved[0][1]} other than the plan: 75 and 81 never landed')
    if sorted(map(str, server_units)) != sorted(map(str, units)):
        errors.append('the server would hold other unit rows than the plan')
    if (len(rows), n_pull, len(units)) != (519, 97, 280):
        errors.append(f'the plan is {len(rows)} steps, {n_pull} pull groups, {len(units)} unit rows (want 519, 97, 280)')
    for seq, (kind, x, y, z) in sorted(DMW_FLOAT_SAFE_ROWS.items()):
        row = server.get((0, seq))
        if row is None:
            errors.append(f'leg 0 seq {seq} is missing')
            continue
        got = (row['kind'], float(row['x']), float(row['y']), float(row['z']))
        if got != (kind, x, y, z):
            errors.append(f'leg 0 seq {seq} is {got}, want {(kind, x, y, z)}')
    legacy = {}
    for base in DMW_FLOAT_SAFE_LEGACY:
        legacy.update(dmw_update_sets(os.path.join(ROOT, 'sql', 'world', base)))
    wrote = dmw_update_sets(path)
    if sorted(wrote) != sorted(DMW_FLOAT_SAFE_ROWS):
        errors.append(f'the migration updates seqs {sorted(wrote)}, want {sorted(DMW_FLOAT_SAFE_ROWS)}')
    for seq in sorted(set(wrote) & set(DMW_FLOAT_SAFE_ROWS)):
        if wrote[seq] != legacy.get(seq):
            errors.append(f'leg 0 seq {seq}: the SET clause is not the one 75/81 writes, character for character: '
                          f'{wrote[seq][:100]}')
    for stmt in _split_sql_statements(text):
        m = re.match(r"^UPDATE\s+`?ai_dungeon_step`?\s+SET\s+", stmt, re.I | re.S)
        if not m:
            continue
        parts = _split_outside(stmt[m.end():], r"\s+WHERE\s+")
        cols = set()
        for clause in _where_clauses(" WHERE ".join(parts[1:])):
            mc = re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*=\s*(.+)", clause)
            if not mc:
                errors.append(f'an UPDATE is keyed on {clause.strip()!r}, not on (plan, leg, seq, kind) alone')
                break
            cols.add(mc.group(1))
        if cols and cols != {'plan', 'leg', 'seq', 'kind'}:
            errors.append(f'an UPDATE is keyed on {sorted(cols)}, want plan, leg, seq and kind')

    # 3. Liveness with the helper's own owners and lane ends on the server model (DMW_NEUTRAL left out, the same dz 8): the rest
    #    30 yd or more from every living Eldreth ghost, the stand 30 yd or more from group 28's units and 32 yd or more from every
    #    living ghost but Spirit 20300088 (the row's own, 27-30 yd), and each Spectre point 30 yd or more from every living pack
    #    unit and 0.5 yd or less from its own lane.
    spawns, paths = P.read_spawns(429)
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    owner, per_row = PC.owners_of(server_units, sn, paths, 15.0)
    packs = [s for s in sn if not s['path'] or s['path'] not in paths]

    def alive(q, s):
        o = owner.get(s['guid'])
        return o is None or o > q

    def spot(seq):
        r = server[(0, seq)]
        return (float(r['x']), float(r['y']), float(r['z']))

    def at(s):
        return (s['x'], s['y'], s['z'])

    def nearest(q, p):
        best = (1e9, None)
        for s in packs:
            if not alive(q, s):
                continue
            d = PC._seg_point_z(at(s), p, p, 8.0)
            if d < best[0]:
                best = (d, s)
        return best

    def where(near):
        return f'{near[1]["entry"]} {near[1]["guid"]}' if near[1] is not None else 'no living unit'

    for seq, limit, what in ((102, DMW_FLOAT_SAFE_REST_YD, 'rest'), (103, DMW_FLOAT_SAFE_REST_YD, 'stand')):
        p, q = spot(seq), (0, seq)
        near = nearest(q, p)
        print(f'    seq {seq} {what}: nearest living pack unit {where(near)} at {near[0]:.1f} yd')
        for s in sn:
            if not alive(q, s):
                continue
            d = PC._seg_point_z(at(s), p, p, 8.0)
            if s['guid'] in set(per_row.get((0, 106), ())) and d < limit:
                errors.append(f'the leg 0 seq {seq} {what} is {d:.1f} yd from group 28\'s living {s["entry"]} {s["guid"]} '
                              f'(want {limit:.0f} or more)')
            if s['entry'] not in DMW_ELDRETH_GHOSTS:
                continue
            if s['guid'] == 20300088:
                continue   # the stand pull's own ghost: in shot, out of reach (checked below); the rest has no own ghost
            if seq == 102 and d < DMW_FLOAT_SAFE_REST_YD:
                errors.append(f'the leg 0 seq 102 rest is {d:.1f} yd from the living {s["entry"]} {s["guid"]} (want '
                              f'{DMW_FLOAT_SAFE_REST_YD:.0f} or more)')
            if seq == 103 and d < DMW_FLOAT_SAFE_STAND_YD:
                errors.append(f'the leg 0 seq 103 stand is {d:.1f} yd from the living {s["entry"]} {s["guid"]} (want '
                              f'{DMW_FLOAT_SAFE_STAND_YD:.0f} or more)')
    own = [s for s in sn if s['guid'] == 20300088 and alive((0, 103), s)]
    if not own:
        errors.append('Spirit 20300088 is not alive at the leg 0 seq 103 stand: the pull has no ghost in shot')
    else:
        d = PC._seg_point_z(at(own[0]), spot(103), spot(103), 8.0)
        if not DMW_FLOAT_SAFE_OWN_YD[0] <= d <= DMW_FLOAT_SAFE_OWN_YD[1]:
            errors.append(f'the leg 0 seq 103 stand is {d:.1f} yd from Spirit 20300088 (want '
                          f'{DMW_FLOAT_SAFE_OWN_YD[0]:.0f}-{DMW_FLOAT_SAFE_OWN_YD[1]:.0f})')
    for seq, (lane, _x, _y, _z, _off, _comment) in sorted(DMW_SPECTRE_LANE_POINTS.items()):
        p, q = spot(seq), (0, seq)
        near = nearest(q, p)
        print(f'    seq {seq}: nearest living pack unit {where(near)} at {near[0]:.1f} yd')
        if near[1] is not None and near[0] < DMW_FLOAT_SAFE_POINT_YD:
            errors.append(f'the leg 0 seq {seq} point is {near[0]:.1f} yd from the living {where(near)} (want '
                          f'{DMW_FLOAT_SAFE_POINT_YD:.0f} or more)')
        if lane not in paths:
            errors.append(f'the leg 0 seq {seq} lane {lane} has no path')
            continue
        d = min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[lane], closed=True))
        print(f'    seq {seq}: lane {lane} {d:.2f} yd off')
        if d > DMW_FLOAT_SAFE_LANE_YD:
            errors.append(f'the leg 0 seq {seq} point is {d:.1f} yd from its lane {lane} (want '
                          f'{DMW_FLOAT_SAFE_LANE_YD:.1f} or less)')

    # 4. plan_clearance on leg 0 seq 100-141 finds the same set on the server model and on the overlay.
    span = PC.scope_rows((0, 100, 141))
    after = PC.clearance_findings(server, server_units, 429, neutral=DMW_NEUTRAL, scope=span)
    ref = PC.clearance_findings(rows, units, 429, neutral=DMW_NEUTRAL, scope=span)
    key = lambda f: (f.level, f.leg, f.seq, f.what, f.kind, f.ident, round(f.yd, 3), f.text)
    if {key(f) for f in after} != {key(f) for f in ref}:
        errors.append(f'plan_clearance finds other rows on the server model than in the overlay: '
                      f'{sorted({key(f) for f in after} ^ {key(f) for f in ref})[:3]}')
    print(f'    plan_clearance leg 0 seq 100-141: {len(after)} findings on the server model, {len(ref)} in the overlay '
          f'({sum(1 for f in after if f.level == "error")} errors on the server model)')

    # 5. No migration keys a step or unit row on a FLOAT equality (the two that did, and matched no row, are the only ones).
    for sql in sorted(glob.glob(os.path.join(ROOT, 'sql', 'world', '*.sql'))):
        bname = os.path.basename(sql)
        for stmt in _split_sql_statements(open(sql, encoding='utf-8').read()):
            m = re.match(r"^UPDATE\s+`?ai_dungeon_step(?:_unit)?`?\s+SET\s+", stmt, re.I | re.S)
            if m:
                parts = _split_outside(stmt[m.end():], r"\s+WHERE\s+")
                if len(parts) < 2:
                    continue
                where = " WHERE ".join(parts[1:])
            else:
                m = re.match(r"^DELETE\s+FROM\s+`?ai_dungeon_step(?:_unit)?`?\s+WHERE\s+(.+)$", stmt, re.I | re.S)
                if not m:
                    continue
                where = m.group(1)
            hits = [c.strip() for c in _where_clauses(where) if DMW_FLOAT_KEY.fullmatch(c.strip())]
            if hits and bname not in DMW_FLOAT_SAFE_LEGACY:
                errors.append(f'{bname} keys a step row on the FLOAT column equality {hits[0]}, which matches no server row: '
                              'key it on (plan, leg, seq, kind)')

    # 6. Idempotence on the server model and on the overlay, and the count header.
    for label, base_rows, base_units in (('server', server, server_units), ('overlay', rows, units)):
        once_rows, once_units = apply_migration(base_rows, base_units, text, 'dire_maul_west')
        twice_rows, twice_units = apply_migration(once_rows, once_units, text, 'dire_maul_west')
        if once_rows != twice_rows or sorted(map(str, once_units)) != sorted(map(str, twice_units)):
            errors.append(f'the migration is not idempotent on the {label} rows (a second run writes other rows)')
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in rows}), len(rows), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')
    return errors


DMW_SWEEP_STANDS_FIX = '2026_12_13_07_tortoisebots_plan_dire_maul_west_sweep_stands.sql'
# The old rows the file rewrites, replaces or moves: every other old row is carried over with its own values.
DMW_SWEEP_REPLACED = {(0, 83), (0, 84), (0, 85), (0, 98), (2, 53), (2, 54), (2, 57), (2, 60), (2, 131), (4, 34), (4, 39)}
# Rows the brief moves unchanged (the east ring's catch-all and hold, taken before the walk west).
DMW_SWEEP_MOVED = {(4, 65): (4, 50), (4, 66): (4, 51)}
# (leg, stand move seq) -> the pull or boss row the stand is for.
DMW_SWEEP_STANDS = [(0, 84), (0, 87), (0, 102), (2, 46), (2, 56), (2, 59), (2, 62), (2, 65), (2, 68), (2, 73), (2, 78),
                    (4, 38), (4, 41), (4, 44), (4, 47), (4, 56), (4, 59), (4, 62)]
DMW_SWEEP_OWN_YD = (22.0, 30.0)   # no own unit nearer, and the nearest own unit no farther
DMW_SWEEP_OTHER_YD = 25.0         # every other living unit and lane
DMW_SWEEP_ILLYANNA_YD = 30.0      # her patrol lane, from the stands and rests before her row
DMW_SWEEP_MONSTROSITY_YD = 25.0   # the Residual Monstrosity lane 803001710, 3D, from every leg 4 stand


def _dmw_sweep_own_units(spawns, units, q):
    """The spawns a pull or boss row's unit rows stand on (the same match plan_clearance's owners use)."""
    out = []
    for u in units:
        if (int(u['leg']), int(u['seq'])) != q:
            continue
        for s in spawns:
            if s['entry'] == int(u['entry']) and abs(s['x'] - float(u['x'])) < 0.6 and abs(s['y'] - float(u['y'])) < 0.6 \
                    and abs(s['z'] - float(u['z'])) <= 8.0:
                if s['guid'] not in [x['guid'] for x in out]:
                    out.append(s)
                break
    return out


def _dmw_sweep_point_obj(p, a, b):
    """3D distance from point p to segment a-b (the Monstrosity lane rule)."""
    ax, ay, az = a
    bx, by, bz = b
    dx, dy, dz = bx - ax, by - ay, bz - az
    ln = dx * dx + dy * dy + dz * dz
    t = 0.0 if ln == 0 else max(0.0, min(1.0, ((p[0] - ax) * dx + (p[1] - ay) * dy + (p[2] - az) * dz) / ln))
    return math.sqrt((p[0] - ax - t * dx) ** 2 + (p[1] - ay - t * dy) ** 2 + (p[2] - az - t * dz) ** 2)


def test_dire_maul_west_sweep_stands():
    """The 12-13 sweep (dmw-w1-0152, dmw-w3-0552, dmw-w4-0552): leg 0's groups 16, 17 and 19 are stand pulls from rests,
    Illyanna is pulled before the north corridor (her lane 15.6-18.2 yd off the stands), and the leg 2 and leg 4 pylon rings are
    rebuilt as stand pulls per guardian pair or single, each with its own rest, before the unchanged catch-all and hold. Leg 4's
    group 0 keeps radius 8 (it covered the east ring at 45) and the east ring is taken right after it. Checks the counts, that
    every row the file does not name survives with its own values and unit rows, every named row's values, the stand rule on
    every new stand (the helper's own owners and lane ends), every stand pull's rest, the clearance counts and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_SWEEP_STANDS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_SWEEP_STANDS_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    old, old_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'r2_routes', 'sweep_stands', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    new, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'r2_routes', 'hall_ring_sweep', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []
    n_pull = sum(1 for r in new.values() if r['kind'] == 'pull')

    # 1. The counts, and the file's header line.
    if (len({l for l, _q in new}), len(new), n_pull, len(units)) != (6, 570, 107, 294):
        errors.append(f'the plan is {len(new)} steps, {n_pull} pull groups, {len(units)} unit rows (want 570, 107, 294)')
    head = header_counts(path, 'dire_maul_west')
    want_head = (len({l for l, _q in new}), len(new), n_pull, len(units))
    if head != want_head:
        errors.append(f'the count header says {head}, the plan is {want_head}')

    def core(row):
        return {k: v for k, v in row.items() if k not in ('seq', 'door')}

    def units_of(rows):
        out = {}
        for u in rows:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        return out

    old_u, new_u = units_of(old_units), units_of(units)

    def same_units(a, b):
        ka = sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                     round(float(u['z']), 3), u['role'], u['comment']) for u in old_u.get(a, ()))
        kb = sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                     round(float(u['z']), 3), u['role'], u['comment']) for u in new_u.get(b, ()))
        return ka == kb

    # 2. Every old row the file does not name appears in the new plan with every column but seq, in order, with its unit rows;
    #    legs 1, 3 and 5 are identical row for row.
    for leg in range(6):
        olds = sorted(s for (l, s) in old if l == leg)
        news = sorted(s for (l, s) in new if l == leg)
        pos = 0
        for s in olds:
            if (leg, s) in DMW_SWEEP_REPLACED:
                continue
            if (leg, s) in DMW_SWEEP_MOVED:
                q = DMW_SWEEP_MOVED[(leg, s)]
                if core(old[(leg, s)]) != core(new.get(q, {})) or not same_units((leg, s), q):
                    errors.append(f'leg {leg} seq {s} did not move to seq {q[1]} unchanged')
                continue
            found = None
            for j in range(pos, len(news)):
                q = (leg, news[j])
                if q[1] < s:
                    continue
                if core(old[(leg, s)]) == core(new[q]) and same_units((leg, s), q):
                    found = q
                    pos = j + 1
                    break
            if found is None:
                errors.append(f'leg {leg} seq {s} does not survive the file with its own values and unit rows')
            elif leg in (1, 3, 5) and found[1] != s:
                errors.append(f'leg {leg} seq {s} moved to {found[1]}, but legs 1, 3 and 5 are identical row for row')

    # 3. Every row the file names has the stated values.
    def expect(q, **cols):
        row = new.get(q)
        if row is None:
            errors.append(f'leg {q[0]} seq {q[1]} is missing')
            return None
        for c, w in cols.items():
            got = row[c]
            if c in ('x', 'y', 'z', 'radius'):
                got = round(float(got), 3)
                w = round(float(w), 3)
            elif c in ('entry', 'param', 'flags', 'timeout_s'):
                got, w = int(got), int(w)
            if got != w:
                errors.append(f'leg {q[0]} seq {q[1]} {c} is {row[c]!r}, want {w!r}')
        return row
    expect((0, 83), kind='rest', x=-52.0, y=490.3, z=-3.35, flags=1048576)
    expect((0, 84), kind='move', x=-52.0, y=490.3, z=-3.35)
    expect((0, 85), kind='pull', param=25, flags=8192)
    expect((0, 86), kind='rest', x=-52.0, y=490.3, z=-3.35, flags=1048576)
    expect((0, 87), kind='move', x=-22.0, y=500.0, z=-3.5)
    expect((0, 88), kind='pull', param=25, flags=8192)
    expect((0, 89), kind='rest', x=-22.0, y=500.0, z=-3.5, flags=1048576)
    expect((0, 102), kind='move', x=71.548, y=495.628, z=-3.518)
    expect((0, 103), kind='pull', param=25, flags=8192)
    expect((0, 104), kind='rest', x=71.548, y=495.628, z=-3.518, flags=1048576)
    expect((2, 46), kind='move', x=10.0, y=528.0, z=29.005)
    boss = expect((2, 47), kind='boss', entry=11488)
    if boss is not None and not int(boss['flags']) & 8192:
        errors.append('the Illyanna boss row at leg 2 seq 47 is not a stand pull (flag 8192)')
    expect((2, 48), kind='rest', x=10.0, y=528.0, z=29.005, flags=1048576)
    if [k for k, r in new.items() if r['kind'] == 'boss' and int(r['entry']) == 11488] != [(2, 47)]:
        errors.append('the 11488 boss row is not only the moved leg 2 seq 47 row')
    expect((4, 34), kind='rest', x=95.0, y=700.0, z=-24.52, flags=1048576)
    expect((4, 35), kind='move', x=95.0, y=700.0, z=-24.52)
    expect((4, 36), kind='pull', radius=8.0, param=25, flags=8192)
    expect((4, 37), kind='rest', x=95.0, y=700.0, z=-24.52, flags=1048576)
    catch = expect((4, 50), kind='pull', radius=45.0, flags=0)
    if catch is not None and len(new_u.get((4, 50), ())) != 8:
        errors.append(f'the moved east catch-all owns {len(new_u.get((4, 50), ()))} unit rows, want the 8 guardians')
    expect((4, 51), kind='hold', entry=179504)
    for q in [(0, 83), (0, 84), (0, 86), (0, 87), (0, 89), (0, 102), (0, 104), (2, 46), (2, 48)]:
        if q in new and '0152' not in new[q]['comment'] and '0552' not in new[q]['comment']:
            errors.append(f'leg {q[0]} seq {q[1]} comment does not cite its run')

    # 4. The stand rule on every new stand, with the helper's own owners and lane ends.
    spawns, paths = P.read_spawns(429)
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    owner, per_row = PC.owners_of(units, sn, paths, 15.0)
    lane_end = {}
    for s in sn:
        pid = s['path']
        if not pid or pid not in lane_segs:
            continue
        o = owner.get(s['guid'])
        if pid not in lane_end:
            lane_end[pid] = o
        elif lane_end[pid] is not None:
            lane_end[pid] = None if o is None else max(lane_end[pid], o)

    def alive(o, q):
        return o is None or o > q

    print('    new stand: own yd / nearest other unit / nearest living lane')
    for leg, seq in DMW_SWEEP_STANDS:
        q = (leg, seq)
        stand = new.get(q)
        if stand is None or stand['kind'] != 'move':
            errors.append(f'leg {leg} seq {seq} is not a move stand')
            continue
        pull = new.get((leg, seq + 1))
        if pull is None or pull['kind'] not in ('pull', 'boss') or not int(pull['flags']) & 8192:
            errors.append(f'the stand at leg {leg} seq {seq} is not followed by a stand pull')
            continue
        own = _dmw_sweep_own_units(spawns, units, (leg, seq + 1))
        guardian_stand = all(int(s['entry']) in (11480, 11483) for s in own)
        if not own or (guardian_stand and len(own) > 2):
            errors.append(f'leg {leg} seq {seq + 1} owns {len(own)} units (a guardian stand takes one or two)')
        p = (float(stand['x']), float(stand['y']), float(stand['z']))
        own_d = sorted(round(math.hypot(s['x'] - p[0], s['y'] - p[1]), 2) for s in own)
        if not own_d or own_d[0] < DMW_SWEEP_OWN_YD[0] or own_d[0] > DMW_SWEEP_OWN_YD[1]:
            errors.append(f'the leg {leg} seq {seq} stand is {own_d[0] if own_d else "?"} yd from its nearest own unit '
                          f'(want {DMW_SWEEP_OWN_YD[0]:.0f}-{DMW_SWEEP_OWN_YD[1]:.0f})')
        own_guids = {s['guid'] for s in own}
        near_other, near_lane = (1e9, None), (1e9, None)
        for s in sn:
            if s['guid'] in own_guids or not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z((s['x'], s['y'], s['z']), p, p, 8.0)
            if d < 1e8:
                d = max(0.0, d - s.get('wander', 0.0))
                if d < near_other[0]:
                    near_other = (d, s['guid'])
        for pid, segs in lane_segs.items():
            if not alive(lane_end.get(pid), q):
                continue
            d = min(PC._seg_seg(p, p, a, b, 8.0) for a, b in segs)
            if d < near_lane[0]:
                near_lane = (d, pid)
        print(f'    leg {leg} seq {seq}: own {own_d} other {near_other[0]:.1f} lane {near_lane[0]:.1f}')
        if near_other[0] < DMW_SWEEP_OTHER_YD:
            errors.append(f'the leg {leg} seq {seq} stand is {near_other[0]:.1f} yd from the living unit '
                          f'{near_other[1]} (want {DMW_SWEEP_OTHER_YD:.0f} or more)')
        if leg == 4:
            d = min(_dmw_sweep_point_obj(p, a, b) for a, b in lane_segs[803001710])
            print(f'    leg 4 seq {seq}: Monstrosity lane 803001710 {d:.1f} yd')
            if d < DMW_SWEEP_MONSTROSITY_YD:
                errors.append(f'the leg 4 seq {seq} stand is {d:.1f} yd from the Monstrosity lane 803001710 '
                              f'(want {DMW_SWEEP_MONSTROSITY_YD:.0f} or more)')

    # 5. Every new stand pull is followed by a rest at its stand; Illyanna's rests come before her row.
    pull_seqs = [(leg, seq + 1) for leg, seq in DMW_SWEEP_STANDS]
    for leg, seq in pull_seqs:
        rest = new.get((leg, seq + 1))
        stand = new.get((leg, seq - 1))
        if rest is None or rest['kind'] != 'rest':
            errors.append(f'leg {leg} seq {seq} has no rest right after it')
            continue
        if (round(float(rest['x']), 3), round(float(rest['y']), 3), round(float(rest['z']), 3)) != \
                (round(float(stand['x']), 3), round(float(stand['y']), 3), round(float(stand['z']), 3)):
            errors.append(f'the rest after leg {leg} seq {seq} is not at its stand')
    if lane_segs.get(800843810):
        for s in sorted(q[1] for q in new if q[0] == 2 and q[1] < 47):
            row = new[(2, s)]
            if row['kind'] == 'rest' or (s + 1 < 150 and new.get((2, s + 1), {}).get('kind') in ('pull', 'boss')
                                         and int(new[(2, s + 1)]['flags']) & 8192):
                if (2, s) == (2, 46):
                    continue   # Illyanna's own stand: 28.4 yd from her spawn, 31.7 yd from her lane
                d = min(PC._seg_point_z((float(row['x']), float(row['y']), float(row['z'])), a, b, 8.0)
                        for a, b in lane_segs[800843810])
                if d < DMW_SWEEP_ILLYANNA_YD:
                    errors.append(f'leg 2 seq {s} is {d:.1f} yd from Illyanna\'s lane (want {DMW_SWEEP_ILLYANNA_YD:.0f} or more)')

    # 6. Leg 4 rows 33..51: no pull above radius 8 except the moved catch-all.
    for s in range(33, 52):
        row = new.get((4, s))
        if row is not None and row['kind'] == 'pull' and float(row['radius']) > 8.0 and s != 50:
            errors.append(f'leg 4 seq {s} is a pull of radius {row["radius"]}, want 8 or less except the seq 50 catch-all')

    # 7. plan_clearance on the rows this file changes: the errors may not grow (the helper model moved with the rows).
    scope = PC.scope_rows((0, 83, 110), (2, 40, 90), (4, 30, 75))
    old_f = PC.clearance_findings(old, old_units, 429, neutral=DMW_NEUTRAL, scope=scope)
    new_f = PC.clearance_findings(new, units, 429, neutral=DMW_NEUTRAL, scope=scope)
    old_e = sum(1 for f in old_f if f.level == 'error')
    new_e = sum(1 for f in new_f if f.level == 'error')
    print(f'    plan_clearance scoped: old {len(old_f)} findings ({old_e} errors), '
          f'new {len(new_f)} findings ({new_e} errors)')
    if new_e > old_e:
        errors.append(f'plan_clearance finds {new_e} errors on the new rows, more than the {old_e} before the file')
        for f in new_f[:10]:
            if f.level == 'error':
                print('     ', f.text)

    # 8. Idempotence, and no float-keyed statement (the DELETE keys are plan/leg/seq only).
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != twice_r or sorted(map(str, once_u)) != sorted(map(str, twice_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_r != new or sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    if dmw_update_sets(path):
        errors.append('the migration updates a row with a SET clause; it rewrites whole legs by (plan, leg, seq)')
    for stmt in _split_sql_statements(text):
        if re.match(r"^DELETE\s+", stmt, re.I):
            where = stmt[stmt.upper().index('WHERE') + 5:] if 'WHERE' in stmt.upper() else ''
            for clause in _where_clauses(where):
                if not re.fullmatch(r"`?(plan|leg|seq)`?\s*(?:=|>=)\s*(?:'dire_maul_west'|\d+)", clause.strip()):
                    errors.append(f'the migration deletes on {clause.strip()!r}, not on plan/leg/seq alone')
    return errors


DMW_R2_ROUTES_FIX = '2026_12_13_10_tortoisebots_plan_dire_maul_west_r2_routes.sql'
DMW_R2_L0_WALK = [(18.333, 426.667, -8.518), (18.333, 405.333, -3.518), (19.4, 379.2, -3.459), (22.295, 374.852, -3.518),
                  (34.4, 373.0, -3.518), (71.281, 411.895, -3.518), (74.867, 433.333, -3.518), (75.095, 453.785, -3.518)]
DMW_R2_L2_WALK = [(-45.667, 498.667, -3.518), (-47.4, 472.0, -3.518), (-45.438, 412.985, -3.518), (-21.333, 405.333, -3.518),
                  (-19.0, 388.8, -3.518), (-10.733, 376.267, -3.518), (6.215, 368.695, -3.176), (18.333, 384.0, -3.518),
                  (19.4, 412.267, -3.466), (22.067, 453.333, -23.057), (47.281, 497.762, -23.218), (49.133, 525.067, -23.218)]
DMW_R2_SPECTRE_STAND = (38.0, 481.4, -23.16)   # on the ramp walk, 28.5 yd from the lane of Spectre 20300100
DMW_R2_REST_YD = 25.0              # no living unit or lane nearer than this at the new rests and stands
DMW_R2_NEW = {(0, s) for s in range(101, 110)} | {(2, s) for s in range(9, 24)} | {(2, 25), (2, 26), (2, 28)}


def dmw_r2_map(leg, s):
    """Old (leg, seq) -> new (leg, seq) of every old row the r2 file carries over; None for a dropped row."""
    if leg == 0:
        return None if s == 101 else (0, s if s < 101 else s + 8)
    if leg == 2:
        if s < 9:
            return (2, s)
        if s == 9:
            return (2, 27)
        if s == 130:
            return (2, 20)   # the Spectre 20300100 pull, replaced by a stand pull
        corridor = {43: 62, 47: 63, 48: 64, 46: 65, 44: 66, 45: 67}
        if s in corridor:
            return (2, corridor[s])
        return (2, s + 19 if s < 130 else s + 18)
    if leg == 3:
        if s == 17:
            return (2, 24)
        return (3, s if s < 17 else s - 1)
    return (leg, s)


def test_dire_maul_west_r2_routes():
    """The r1 segment runs of 12-13 (dmw-r1s1-0756, dmw-r1s2-0756, dmw-r1s4-0756): leg 0 walks the ramp to group 19 and rests
    there instead of resting 26.4 yd from Tendris; leg 2 kills the lower-hall patroller Spectre 20300100 first from a ramp stand,
    walks the whole party down, clears the other lower-hall pack before group 2, and takes Illyanna before the -20 pack; leg 3
    loses the moved pack; leg 4's seq 66 hold reads the crystal event data. Checks the counts, that every old row survives with
    its own values and unit rows, every named row, the cross-floor guard, the 25 yd rule at the new rests and stands, the
    clearance counts and idempotence."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_R2_ROUTES_FIX)
    if not os.path.exists(path):
        return [f'{DMW_R2_ROUTES_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    old, old_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'r2_routes', 'hall_ring_sweep', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    new, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []
    n_pull = sum(1 for r in new.values() if r['kind'] == 'pull')

    # 1. The counts, and the file's header line.
    got = (len({l for l, _q in new}), len(new), n_pull, len(units))
    if got != (6, 595, 107, 294):
        errors.append(f'the plan is {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows (want 595, 107, 294)')
    if len(new) != len(old) + 25:
        errors.append(f'the file adds {len(new) - len(old)} step rows (want 25)')
    head = header_counts(path, 'dire_maul_west')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    for leg in (0, 2, 3):   # the legs the file rewrites stay contiguous from 0 (leg 1 has gaps of its own)
        seqs = sorted(s for (l, s) in new if l == leg)
        if seqs != list(range(len(seqs))):
            errors.append(f'leg {leg} seqs are not 0..{len(seqs) - 1}')

    def core(row, drop=('seq', 'door')):
        return {k: v for k, v in row.items() if k not in drop}

    def units_of(rows):
        out = {}
        for u in rows:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        return out

    old_u, new_u = units_of(old_units), units_of(units)

    def ukey(group):
        return sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                       round(float(u['z']), 3), u['role'], u['comment']) for u in group)

    # 2. Every old row appears in the new plan at its mapped seq with every column but seq (and the named exceptions), with its
    #    unit rows; legs 1, 4 and 5 are identical row for row; the new rows are exactly DMW_R2_NEW plus the mapped ones.
    image = set()
    for q in sorted(old):
        mq = dmw_r2_map(*q)
        if mq is None:
            continue
        image.add(mq)
        if q == (2, 130):
            continue   # checked below as the stand pull
        if mq not in new:
            errors.append(f'old leg {q[0]} seq {q[1]} has no new row at leg {mq[0]} seq {mq[1]}')
            continue
        drop = ('seq', 'door')
        if q == (3, 17):
            drop = ('seq', 'door', 'leg', 'comment')   # moved to leg 2 with a new comment
        elif q == (2, 46):
            drop = ('seq', 'door', 'comment')
        elif q == (4, 66):
            drop = ('seq', 'door', 'entry', 'param', 'flags', 'comment')
        if core(old[q], drop) != core(new[mq], drop):
            errors.append(f'old leg {q[0]} seq {q[1]} is not leg {mq[0]} seq {mq[1]} with its own values')
        if ukey(old_u.get(q, ())) != ukey(new_u.get(mq, ())):
            errors.append(f'old leg {q[0]} seq {q[1]} lost or changed its unit rows at leg {mq[0]} seq {mq[1]}')
        if q[0] in (1, 4, 5) and mq != q:
            errors.append(f'leg {q[0]} seq {q[1]} moved, but legs 1, 4 and 5 are identical row for row')
    if set(new) != image | DMW_R2_NEW:
        errors.append(f'the new plan has rows {sorted(set(new) - image - DMW_R2_NEW)} no brief row names and lacks '
                      f'{sorted((image | DMW_R2_NEW) - set(new))}')
    for leg in (0, 2, 3):   # the order of the carried rows inside each leg
        pairs = sorted((q[1], dmw_r2_map(*q)) for q in old if q[0] == leg and q != (2, 130) and dmw_r2_map(*q)
                       and dmw_r2_map(*q)[0] == leg)
        news = [m[1] for _s, m in pairs]
        if leg == 2:
            corridor = {62, 63, 64, 65, 66, 67}
            news = [n for n in news if n not in corridor]
        if news != sorted(news):
            errors.append(f'leg {leg}: the carried rows changed their relative order')

    # 3. Every row the file names has the stated values.
    def expect(q, **cols):
        row = new.get(q)
        if row is None:
            errors.append(f'leg {q[0]} seq {q[1]} is missing')
            return None
        for c, w in cols.items():
            gotv = row[c]
            if c in ('x', 'y', 'z', 'radius'):
                gotv, w = round(float(gotv), 3), round(float(w), 3)
            elif c in ('entry', 'param', 'flags', 'timeout_s'):
                gotv, w = int(gotv), int(w)
            if gotv != w:
                errors.append(f'leg {q[0]} seq {q[1]} {c} is {row[c]!r}, want {w!r}')
        return row
    old_moves = {(round(float(r['x']), 3), round(float(r['y']), 3), round(float(r['z']), 3))
                 for r in old.values() if r['kind'] in ('move', 'move_direct')}
    for i, p in enumerate(DMW_R2_L0_WALK):
        expect((0, 101 + i), kind='move', x=p[0], y=p[1], z=p[2], flags=0)
        if p not in old_moves:
            errors.append(f'leg 0 walk point {p} is not a move row of the old plan')
    expect((0, 109), kind='rest', x=71.548, y=495.628, z=-3.518, flags=1048576)
    expect((0, 110), kind='move', x=71.548, y=495.628, z=-3.518)
    expect((0, 111), kind='pull', param=25, flags=8192)
    expect((0, 112), kind='rest', x=71.548, y=495.628, z=-3.518, flags=1048576)
    walk2 = [(2, 9 + i) for i in range(10)] + [(2, 22), (2, 23)]
    for q, p in zip(walk2, DMW_R2_L2_WALK):
        expect(q, kind='move', x=p[0], y=p[1], z=p[2], flags=0)
        if p not in old_moves:
            errors.append(f'leg 2 walk point {p} is not a move row of the old plan')
    st = DMW_R2_SPECTRE_STAND
    expect((2, 19), kind='move', x=st[0], y=st[1], z=st[2], flags=0)
    expect((2, 20), kind='pull', entries='11473', x=47.321, y=508.284, z=-23.305, radius=5.5, param=25, flags=8192)
    expect((2, 21), kind='rest', x=st[0], y=st[1], z=st[2], flags=1048576)
    expect((2, 24), kind='pull', entries='11475,11471', x=29.27, y=554.02, z=-23.3, radius=10.6, param=0, flags=0)
    expect((2, 25), kind='rest', x=49.133, y=525.067, z=-23.218, flags=1048576)
    expect((2, 26), kind='move', x=25.667, y=547.2, z=-23.218, flags=0)
    expect((2, 27), kind='pull', entries='11471,11475', x=-18.95, y=557.79, z=-23.3)
    expect((2, 28), kind='rest', x=25.667, y=547.2, z=-23.218, flags=1048576)
    expect((2, 62), kind='move', x=10.0, y=528.0, z=29.005)
    boss = expect((2, 63), kind='boss', entry=11488, flags=8192)
    expect((2, 64), kind='rest', x=10.0, y=528.0, z=29.005, flags=1048576)
    expect((2, 65), kind='move', x=10.0, y=528.0, z=29.005)
    expect((2, 66), kind='pull', x=-20.031, y=528.071, z=28.603, flags=8192)
    expect((2, 67), kind='rest', x=10.0, y=528.0, z=29.005, flags=1048576)
    if boss is not None and 'steps 250/251' not in new[(2, 65)]['comment']:
        errors.append('leg 2 seq 65 comment does not cite dmw-r1s2-0756 steps 250/251')
    expect((4, 66), kind='hold', entry=1, param=3, flags=8, x=-155.433, y=734.166, z=-24.622, radius=45.0, timeout_s=120,
           entries='')
    expect((4, 51), kind='hold', entry=179504)
    for q in sorted(DMW_R2_NEW - {(2, 20)}):
        if '-r1s' not in new[q]['comment'] and q not in {(0, 109)}:
            errors.append(f'leg {q[0]} seq {q[1]} comment does not cite its run')
    if '-r1s' not in new[(0, 109)]['comment'] or '-r1s4' not in new[(4, 66)]['comment']:
        errors.append('the leg 0 seq 109 rest or the leg 4 seq 66 hold does not cite its run')
    for q in sorted(DMW_R2_NEW):
        r = new[q]
        if r['kind'] == 'move' and int(r['flags']) != 0:
            errors.append(f'new move leg {q[0]} seq {q[1]} has flags {r["flags"]}, want 0')
        if r['kind'] == 'rest' and int(r['flags']) != 1048576:
            errors.append(f'new rest leg {q[0]} seq {q[1]} has flags {r["flags"]}, want 1048576')
    # the moved pull appears once and no leg 3 row keeps its unit rows
    pack_xyz = (29.27, 554.02, -23.3)
    pack_rows = [q for q, r in new.items() if r['kind'] == 'pull' and (round(float(r['x']), 3), round(float(r['y']), 3),
                                                                      round(float(r['z']), 3)) == pack_xyz]
    if pack_rows != [(2, 24)]:
        errors.append(f'the lower-hall pack pull is at {pack_rows}, want only (2, 24)')
    pack_units = {(int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in old_u[(3, 17)]}
    for q, group in new_u.items():
        if q[0] == 3 and pack_units & {(int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3)) for u in group}:
            errors.append(f'leg 3 seq {q[1]} still carries a unit row of the moved lower-hall pack')
    # the Spectre has one pull row, and its unit row moved with it
    spec_rows = sorted((int(u['leg']), int(u['seq'])) for u in units if int(u['entry']) == 11473
                       and abs(float(u['x']) + 44.404) < 0.01 and abs(float(u['y']) - 601.338) < 0.01)
    if spec_rows != [(2, 20)]:
        errors.append(f'the Spectre 20300100 spawn point is owned by unit rows at {spec_rows}, want only (2, 20)')
    if ukey(old_u.get((2, 130), ())) != ukey(new_u.get((2, 20), ())) or len(new_u.get((2, 20), ())) != 1:
        errors.append('the Spectre 20300100 unit row did not move to leg 2 seq 20 unchanged')
    # Illyanna before the -20 pack, a stand move right before each of them
    if not (63 < 66):
        errors.append('Illyanna is not before the -20 pack')
    # no rest within 30 yd of Tendris in leg 0 before his boss row
    spawns, paths = P.read_spawns(429)
    tend = [s for s in spawns if int(s['entry']) == 11489]
    boss0 = [q for q, r in new.items() if q[0] == 0 and r['kind'] == 'boss' and int(r['entry']) == 11489]
    if len(tend) != 1 or boss0 != [(0, 200)]:
        errors.append(f'Tendris spawns {len(tend)}, boss rows {boss0} (want one spawn, one boss row at (0, 200))')
    else:
        for (leg, seq), r in sorted(new.items()):
            if leg == 0 and seq < 200 and r['kind'] == 'rest':
                d = math.hypot(float(r['x']) - tend[0]['x'], float(r['y']) - tend[0]['y'])
                if d < 30.0:
                    errors.append(f'leg 0 seq {seq} rests {d:.1f} yd from Tendris (want 30 or more)')

    # 4. Cross-floor guard: every pull from (2, 8) to the group 2 pull has its nearest unit within 8 yd in z of the move before.
    for seq in range(8, 28):
        r = new[(2, seq)]
        if r['kind'] != 'pull':
            continue
        prev = new[(2, seq - 1)]
        if prev['kind'] != 'move':
            errors.append(f'leg 2 seq {seq} is not preceded by a move row')
            continue
        pz = float(prev['z'])
        near = min(new_u.get((2, seq), []), key=lambda u: math.dist((float(u['x']), float(u['y']), float(u['z'])),
                                                                     (float(prev['x']), float(prev['y']), pz)), default=None)
        if near is None or abs(float(near['z']) - pz) > 8.0:
            errors.append(f'leg 2 seq {seq}: nearest unit z {near and near["z"]} is not within 8 yd of the move at z {pz}')

    # 5. The 25 yd rule at the new rests and stands, with the helper's own owners and lane ends (DMW_NEUTRAL left out, dz 8).
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    owner, _per_row = PC.owners_of(units, sn, paths, 15.0)
    lane_end = {}
    for s in sn:
        pid = s['path']
        if not pid or pid not in lane_segs:
            continue
        o = owner.get(s['guid'])
        if pid not in lane_end:
            lane_end[pid] = o
        elif lane_end[pid] is not None:
            lane_end[pid] = None if o is None else max(lane_end[pid], o)

    def alive(o, q):
        return o is None or o > q

    print('    new rest or stand: nearest living unit / nearest living lane (own pull excluded at a stand)')
    for q in [(2, 19), (2, 21), (2, 25), (2, 28), (2, 62), (2, 65)]:
        r = new[q]
        p = (float(r['x']), float(r['y']), float(r['z']))
        nxt = new.get((q[0], q[1] + 1))
        own = set()
        if r['kind'] == 'move' and nxt is not None and nxt['kind'] in ('pull', 'boss') and int(nxt['flags']) & 8192:
            own = {s['guid'] for s in _dmw_sweep_own_units(spawns, units, (q[0], q[1] + 1))}
        near_u, near_l = (1e9, None), (1e9, None)
        for s in sn:
            if s['guid'] in own or not alive(owner.get(s['guid']), q):
                continue
            d = PC._seg_point_z((s['x'], s['y'], s['z']), p, p, 8.0)
            if d < 1e8:
                d = max(0.0, d - s.get('wander', 0.0))
                if d < near_u[0]:
                    near_u = (d, s['guid'])
        for pid, segs in lane_segs.items():
            if not alive(lane_end.get(pid), q):
                continue
            d = min(PC._seg_seg(p, p, a, b, 8.0) for a, b in segs)
            if d < near_l[0]:
                near_l = (d, pid)
        print(f'    leg {q[0]} seq {q[1]} {r["kind"]} {p}: unit {near_u[0]:.1f} (guid {near_u[1]}), lane {near_l[0]:.1f} ({near_l[1]})')
        if near_u[0] < DMW_R2_REST_YD or near_l[0] < DMW_R2_REST_YD:
            errors.append(f'leg {q[0]} seq {q[1]}: a living unit {near_u[0]:.1f} yd or lane {near_l[0]:.1f} yd off '
                          f'(want {DMW_R2_REST_YD:.0f} or more)')
    # the Spectre stand sees its own lane at 25-30 yd
    d = min(PC._seg_seg(DMW_R2_SPECTRE_STAND, DMW_R2_SPECTRE_STAND, a, b, 8.0) for a, b in lane_segs[803001000])
    print(f'    Spectre stand to its own lane 803001000: {d:.1f} yd')
    if not 25.0 <= d <= 30.0:
        errors.append(f'the Spectre stand is {d:.1f} yd from its lane (want 25-30)')
    if owner.get(20300100) != (2, 20):
        errors.append(f'Spectre 20300100 is owned by {owner.get(20300100)}, want (2, 20)')

    # 6. plan_clearance on the rows this file changes: the counts may not grow.
    scope = PC.scope_rows((0, 95, 125), (2, 0, 80), (3, 10, 30))
    old_f = PC.clearance_findings(old, old_units, 429, neutral=DMW_NEUTRAL, scope=scope)
    new_f = PC.clearance_findings(new, units, 429, neutral=DMW_NEUTRAL, scope=scope)
    print(f'    plan_clearance scoped: old {len(old_f)} findings, new {len(new_f)} findings')
    if len(new_f) > len(old_f):
        errors.append(f'plan_clearance finds {len(new_f)} on the new rows, more than the {len(old_f)} before the file')
        for f in new_f[:10]:
            print('     ', f.text)

    # 7. Idempotence, no float key, and the file rebuilds the plan.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != twice_r or sorted(map(str, once_u)) != sorted(map(str, twice_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_r != new or sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    for stmt in _split_sql_statements(text):
        if re.match(r"^(DELETE|UPDATE)\s+", stmt, re.I):
            where = _split_outside(stmt, r"\s+WHERE\s+")[-1]
            for clause in _where_clauses(where):
                if not re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*(?:=|>=)\s*(?:'[a-z_]+'|\d+)", clause.strip()):
                    errors.append(f'the migration keys a statement on {clause.strip()!r}, not on plan/leg/seq/kind alone')
    return errors


DMW_HALL_RING_SWEEP_FIX = '2026_12_13_15_tortoisebots_plan_dire_maul_west_hall_ring_sweep.sql'
DMW_HALL_RING_CAMP = (95.594, 509.64, -4.396)     # group 0's Spirit spawn 20300085, dead at (1,12)
DMW_HALL_RING_POINT = (95.615, 532.214, -4.395)   # where the ring's south side passes the camp, 22.6 yd off
DMW_HALL_RING_SPAWNS = {15: 20300217, 17: 20300216, 20: 20300215, 22: 20300214, 25: 20300213, 27: 20300218}
DMW_HALL_RING_PATHS = {20300217: 803002170, 20300216: 803002160, 20300215: 803002150,
                       20300214: 803002140, 20300213: 803002130, 20300218: 803002180}
DMW_HALL_RING_CAMP_YD = 30.0        # every living non-ring unit or lane stands this far from the camp and its rest
DMW_HALL_RING_POINT_YD = 12.0       # every living non-ring pack stands this far from a sweep point (beyond the 10 yd assist)
DMW_HALL_RING_LANE_YD = 0.5         # a sweep point sits on its own lane
DMW_HALL_RING_SHOT_YD = 28.5        # and inside the stand pull's shot of the camp
DMW_HALL_RING_CAMP_MAX_X = 103.33   # the camp stands west of this x: the creature-update cells hold the whole ring


def dmw_hall_ring_spectre(guid):
    return (f'Eldreth Spectre {guid} (hall ring lane {DMW_HALL_RING_PATHS[guid]}), stand pull from the hall camp; centred '
            f'where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)')


DMW_HALL_RING_ROWS = {
    13: ('rest',) + DMW_HALL_RING_CAMP + (0.0, 0, 1048576, '', 0, 'rest at the hall Spectre camp after group 0 (dmw-r2s2-1306)'),
    14: ('move',) + DMW_HALL_RING_CAMP + (0.0, 0, 0, '', 0, "hall Spectre camp: group 0's spot, 22.6 yd off the ring's south side, "
                                                       "every living pack 36.9 yd or more; x < 103.33 keeps the ring updating"),
    15: ('pull',) + DMW_HALL_RING_POINT + (5.5, 25, 8192, '11473', 0, dmw_hall_ring_spectre(20300217)),
    16: ('move',) + DMW_HALL_RING_CAMP + (0.0, 0, 0, '', 0, 'hall Spectre camp'),
    17: ('pull',) + DMW_HALL_RING_POINT + (5.5, 25, 8192, '11473', 0, dmw_hall_ring_spectre(20300216)),
    18: ('rest',) + DMW_HALL_RING_CAMP + (0.0, 0, 1048576, '', 0, 'rest to the full lines at the hall Spectre camp'),
    19: ('move',) + DMW_HALL_RING_CAMP + (0.0, 0, 0, '', 0, 'hall Spectre camp'),
    20: ('pull',) + DMW_HALL_RING_POINT + (5.5, 25, 8192, '11473', 0, dmw_hall_ring_spectre(20300215)),
    21: ('move',) + DMW_HALL_RING_CAMP + (0.0, 0, 0, '', 0, 'hall Spectre camp'),
    22: ('pull',) + DMW_HALL_RING_POINT + (5.5, 25, 8192, '11473', 0, dmw_hall_ring_spectre(20300214)),
    23: ('rest',) + DMW_HALL_RING_CAMP + (0.0, 0, 1048576, '', 0, 'rest to the full lines at the hall Spectre camp'),
    24: ('move',) + DMW_HALL_RING_CAMP + (0.0, 0, 0, '', 0, 'hall Spectre camp'),
    25: ('pull',) + DMW_HALL_RING_POINT + (5.5, 25, 8192, '11473', 0, dmw_hall_ring_spectre(20300213)),
    26: ('move',) + DMW_HALL_RING_CAMP + (0.0, 0, 0, '', 0, 'hall Spectre camp'),
    27: ('pull',) + DMW_HALL_RING_POINT + (5.5, 25, 8192, '11473', 0, dmw_hall_ring_spectre(20300218)),
    28: ('rest',) + DMW_HALL_RING_CAMP + (0.0, 0, 1048576, '', 0,
                                         'rest to the full lines before pull group 1 (every hall-ring Spectre is dead)'),
}


def test_dire_maul_west_hall_ring_sweep():
    """The r2 segment run dmw-r2s2-1306 (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 137-280): at step
    212 = (1,14), still in the rest before pull group 1, five Eldreth Spectres 11473 walked into the party and the mage, tank,
    rogue and hunter died; two resumes wiped the area twice more. Six Spectres 20300213-20300218 walk one shared ring through
    the lower hall, 9.3 yd from the (1,13) rest point, and the plan only killed them at (2,44), (2,112) and (3,19), all after
    leg 1. The file camps leg 1 at group 0's Spirit spawn and stand-pulls each Spectre from the point where the ring passes the
    camp. Checks: the counts and count line, every other row and unit row preserved, the 16 new rows, each sweep point on its
    own lane and inside the stand pull's shot with its unit row on the DB spawn and one owner per ring spawn, the camp and point
    clear of every living unit and lane at (1,14) and the ring dead by (1,29), plan_clearance not grown, idempotence and no
    float key."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_HALL_RING_SWEEP_FIX)
    if not os.path.exists(path):
        return [f'{DMW_HALL_RING_SWEEP_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    old, old_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'hall_ring_sweep', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    new, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []
    n_pull = sum(1 for r in new.values() if r['kind'] == 'pull')

    # 1. The counts, and the file's header line.
    got = (len({l for l, _q in new}), len(new), n_pull, len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    if len(new) != len(old) + 16 or len(units) != len(old_units) + 6:
        errors.append(f'the file adds {len(new) - len(old)} step rows and {len(units) - len(old_units)} unit rows '
                      f'(want 16 and 6)')

    # 2. Preservation: legs 0, 2, 3, 4, 5 and leg 1 seq <= 12 row for row; old (1,13)-(1,15) at (1,29)-(1,31).
    def core(row, drop=('seq', 'door')):
        return {k: v for k, v in row.items() if k not in drop}

    def units_of(rows):
        out = {}
        for u in rows:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        return out

    old_u, new_u = units_of(old_units), units_of(units)

    def ukey(group):
        return sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                       round(float(u['z']), 3), u['role'], u['comment']) for u in group)

    for q in sorted(old):
        mq = (1, q[1] + 16) if q[0] == 1 and q[1] in (13, 14, 15) else q
        if mq not in new:
            errors.append(f'old leg {q[0]} seq {q[1]} has no new row at leg {mq[0]} seq {mq[1]}')
            continue
        if core(old[q]) != core(new[mq]):
            errors.append(f'old leg {q[0]} seq {q[1]} is not leg {mq[0]} seq {mq[1]} with its own values')
        if ukey(old_u.get(q, ())) != ukey(new_u.get(mq, ())):
            errors.append(f'old leg {q[0]} seq {q[1]} lost or changed its unit rows at leg {mq[0]} seq {mq[1]}')
    expected = {((1, q[1] + 16) if q[0] == 1 and q[1] in (13, 14, 15) else q) for q in old} | {(1, s) for s in range(13, 29)}
    if set(new) != expected:
        errors.append(f'the new plan has rows {sorted(set(new) - expected)} no brief row names and lacks '
                      f'{sorted(expected - set(new))}')

    # 3. The rows 13-28 exactly as the table, and a move at the camp right before every stand pull.
    spawns, paths = P.read_spawns(429)
    print('    new leg 1 rows:')
    for seq in range(13, 29):
        row = new.get((1, seq))
        if row is None:
            errors.append(f'leg 1 seq {seq} is missing')
            continue
        gotr = (row['kind'], round(float(row['x']), 3), round(float(row['y']), 3), round(float(row['z']), 3),
                round(float(row['radius']), 3), int(row['param']), int(row['flags']), row['entries'],
                int(row['timeout_s']), row['comment'])
        want = DMW_HALL_RING_ROWS[seq]
        wantr = (want[0], round(want[1], 3), round(want[2], 3), round(want[3], 3), round(want[4], 3), want[5], want[6],
                 want[7], want[8], want[9])
        if gotr != wantr:
            errors.append(f'leg 1 seq {seq} is {gotr}, want {wantr}')
        extra = ''
        if row['kind'] == 'pull':
            s = [x for x in spawns if x['guid'] == DMW_HALL_RING_SPAWNS[seq]][0]
            lane = DMW_HALL_RING_PATHS[s['guid']]
            segs = PC._segments(paths[lane], closed=True)
            lane_d = min(PC._seg_point_z((float(row['x']), float(row['y']), float(row['z'])), a, b, 8.0) for a, b in segs)
            extra = (f' spawn {s["guid"]} {s["entry"]} lane {lane} {lane_d:.3f} yd off, '
                     f'{math.dist(DMW_HALL_RING_POINT, DMW_HALL_RING_CAMP):.1f} yd from the camp')
        print(f'    seq {seq} {row["kind"]} ({row["x"]}, {row["y"]}, {row["z"]}) r {row["radius"]} p {row["param"]} '
              f'f {row["flags"]} e {row["entries"]!r}{extra}')
    for seq in DMW_HALL_RING_SPAWNS:
        prev = new.get((1, seq - 1))
        if prev is None or prev['kind'] != 'move' or (round(float(prev['x']), 3), round(float(prev['y']), 3),
                                                      round(float(prev['z']), 3)) != DMW_HALL_RING_CAMP:
            errors.append(f'leg 1 seq {seq} is not preceded by a move at the camp')

    # 4. Each sweep point on its own lane and in shot; its unit row on the DB spawn; one owner per ring spawn.
    by_guid = {s['guid']: s for s in spawns}
    sn = [s for s in spawns if s['guid'] < PC.POOL_GUID and s['entry'] not in DMW_NEUTRAL]
    owner, per_row = PC.owners_of(units, sn, paths, 15.0)
    point_camp = math.dist(DMW_HALL_RING_POINT, DMW_HALL_RING_CAMP)
    print(f'    camp {DMW_HALL_RING_CAMP} -> point {DMW_HALL_RING_POINT}: {point_camp:.1f} yd')
    if point_camp > DMW_HALL_RING_SHOT_YD:
        errors.append(f'the sweep point is {point_camp:.1f} yd from the camp (want {DMW_HALL_RING_SHOT_YD:.1f} or less)')
    for seq, guid in sorted(DMW_HALL_RING_SPAWNS.items()):
        r = new[(1, seq)]
        p = (float(r['x']), float(r['y']), float(r['z']))
        s = by_guid[guid]
        lane = DMW_HALL_RING_PATHS[guid]
        d = min(PC._seg_point_z(p, a, b, 8.0) for a, b in PC._segments(paths[lane], closed=True))
        if d > DMW_HALL_RING_LANE_YD:
            errors.append(f'leg 1 seq {seq} point is {d:.2f} yd from its lane {lane} (want {DMW_HALL_RING_LANE_YD:.1f} '
                          f'or less)')
        if math.dist(p, DMW_HALL_RING_CAMP) > DMW_HALL_RING_SHOT_YD:
            errors.append(f'leg 1 seq {seq} point is {math.dist(p, DMW_HALL_RING_CAMP):.1f} yd from the camp')
        row_units = [u for u in new_u.get((1, seq), ())]
        if len(row_units) != 1:
            errors.append(f'leg 1 seq {seq} has {len(row_units)} unit rows (want one)')
            continue
        u = row_units[0]
        du = math.dist((s['x'], s['y'], s['z']), (float(u['x']), float(u['y']), float(u['z'])))
        if int(u['entry']) != 11473 or du > 0.6:
            errors.append(f'leg 1 seq {seq} unit row is entry {u["entry"]} {du:.2f} yd off spawn {guid} (want 11473 on it)')
        if owner.get(guid) != (1, seq) or per_row.get((1, seq)) != [guid]:
            errors.append(f'ring spawn {guid} is owned by {owner.get(guid)} / {per_row.get((1, seq))}, want (1, {seq})')
    if {owner.get(g) for g in DMW_HALL_RING_SPAWNS.values()} != {(1, s) for s in DMW_HALL_RING_SPAWNS}:
        errors.append(f'the six rows do not own the six ring spawns one each: '
                      f'{sorted(str(owner.get(g)) for g in DMW_HALL_RING_SPAWNS.values())}')

    # 5. Liveness at q = (1,14) with the helper's own owners and lane ends (DMW_NEUTRAL left out, dz 8).
    q = (1, 14)
    ring = set(DMW_HALL_RING_SPAWNS.values())
    ring_paths = set(DMW_HALL_RING_PATHS.values())

    def alive(o):
        return o is None or o > q

    lane_segs = {pid: PC._segments(nodes, closed=True) for pid, nodes in paths.items() if nodes}
    lane_end = {}
    for s in sn:
        pid = s['path']
        if not pid or pid not in lane_segs:
            continue
        o = owner.get(s['guid'])
        if pid not in lane_end:
            lane_end[pid] = o
        elif lane_end[pid] is not None:
            lane_end[pid] = None if o is None else max(lane_end[pid], o)

    def at(s):
        return (s['x'], s['y'], s['z'])

    def near(p, include_lanes):
        best = []
        for s in sn:
            if s['guid'] in ring or not alive(owner.get(s['guid'])):
                continue
            d = PC._seg_point_z(at(s), p, p, 8.0)
            if d < 1e8:
                best.append((max(0.0, d - s.get('wander', 0.0)), s['guid'], s['entry'], s['path']))
        best.sort(key=lambda x: (x[0], str(x[1]), str(x[2])))
        if include_lanes:
            for pid, segs in lane_segs.items():
                if pid in ring_paths or not alive(lane_end.get(pid)):
                    continue
                d = min(PC._seg_seg(p, p, a, b, 8.0) for a, b in segs)
                if d < 1e8:
                    best.append((d, None, 'lane', pid))
            best.sort(key=lambda x: (x[0], str(x[1]), str(x[2])))
        return best

    nc = near(DMW_HALL_RING_CAMP, True)
    print('    camp nearest living (guid, entry, lane):',
          ', '.join(f'{d:.1f} yd {g}/{e or "lane"}{"/" + str(pp) if e == "lane" else ""}' for d, g, e, pp in nc[:3]))
    if nc and nc[0][0] < DMW_HALL_RING_CAMP_YD:
        errors.append(f'the camp is {nc[0][0]:.1f} yd from the living {nc[0][2]} {nc[0][1]} (want '
                      f'{DMW_HALL_RING_CAMP_YD:.0f} or more)')
    if DMW_HALL_RING_CAMP[0] >= DMW_HALL_RING_CAMP_MAX_X:
        errors.append(f'the camp x {DMW_HALL_RING_CAMP[0]} is not west of {DMW_HALL_RING_CAMP_MAX_X}')
    for seq, guid in sorted(DMW_HALL_RING_SPAWNS.items()):
        p = (float(new[(1, seq)]['x']), float(new[(1, seq)]['y']), float(new[(1, seq)]['z']))
        packs = [(d, g, e, pp) for d, g, e, pp in near(p, False) if pp == 0]
        print(f'    point (1,{seq}) nearest living pack:',
              ', '.join(f'{d:.1f} yd {g}/{e}' for d, g, e, pp in packs[:3]))
        if packs and packs[0][0] < DMW_HALL_RING_POINT_YD:
            errors.append(f'leg 1 seq {seq} point is {packs[0][0]:.1f} yd from the living {packs[0][2]} {packs[0][1]} '
                          f'(want {DMW_HALL_RING_POINT_YD:.0f} or more)')
    late = {g: owner.get(g) for g in sorted(ring)}
    print('    ring owners:', late)
    if any(o is None or o > (1, 27) for o in late.values()):
        errors.append(f'a ring spawn is still alive at (1,29): {late}')

    # 6. plan_clearance on the rows this file changes: the counts may not grow.
    scope = PC.scope_rows((1, 0, 40), (2, 0, 20))
    old_f = PC.clearance_findings(old, old_units, 429, neutral=DMW_NEUTRAL, scope=scope)
    new_f = PC.clearance_findings(new, units, 429, neutral=DMW_NEUTRAL, scope=scope)
    print(f'    plan_clearance scoped: old {len(old_f)} findings, new {len(new_f)} findings')
    for f in new_f:
        print('     ', f.text)
    if len(new_f) > len(old_f):
        errors.append(f'plan_clearance finds {len(new_f)} on the new rows, more than the {len(old_f)} before the file')

    # 7. Idempotence, the rebuilt plan, and no float key.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != twice_r or sorted(map(str, once_u)) != sorted(map(str, twice_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_r != new or sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    for stmt in _split_sql_statements(text):
        if re.match(r"^(DELETE|UPDATE)\s+", stmt, re.I):
            where = _split_outside(stmt, r"\s+WHERE\s+")[-1]
            for clause in _where_clauses(where):
                if DMW_FLOAT_KEY.fullmatch(clause.strip()):
                    errors.append(f'the migration keys a row on the FLOAT column equality {clause.strip()!r}')
                elif not re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*(?:=|>=)\s*(?:'[a-z_]+'|\d+)", clause.strip()):
                    errors.append(f'the migration keys a statement on {clause.strip()!r}, not on plan/leg/seq alone')
    return errors


DMW_PINS = os.path.join(ROOT, 'data', 'plans', 'dire-maul-west-clearance-pins.tsv')
DMW_NEUTRAL = {14361, 14369, 11466}   # the friendly Shen'dralar of the Dire Maul West halls
# plan_clearance on dev grew after this plan's live run (#1004 round 5+): the stand-fallback walk to a pull's own point, the
# lane/unit joiner rule, exact lane geometry and the 10/15 yd walk tiers now report risks the plan was never built against. The
# rows are the live run's; the counts are ratchets: the plan may not add a helper finding.
DMW_PROTECTOR_ERR_BASELINE = 69    # dmw_protector_errors' scoped call on the rewritten leg 0
DMW_CLEARANCE_ERR_BASELINE = 554   # dmw_clearance_errors' all-legs pinned call on the loaded plan


def dmw_clearance_errors(steps, units):
    """Issue #1005 round 4: plan_clearance (the shared helper of TBF #1004) over ALL legs of dire_maul_west as the world database
    loads it (the base file plus every later migration, `final_plan`): every walk 15 yd and every stand 25 yd (24 yd from a lane) off
    every living pack and patrol lane, in plan order. What no row fixes is pinned in data/plans/dire-maul-west-clearance-pins.tsv,
    each pin with a floor and a reason; a pin no finding needs is an error, so a fixed finding cannot stay pinned. Also the pylon
    room: the eight guardians 11480/11483 are pulled by stand pulls (flag 8192) that own at most two of them each (the run met four to
    six at once; the catch-all pull row after them is a fallback), except the room's LAST guardian pull, which may be plain (flags 0)
    when every other ring guardian is already owned by an earlier row: its stand has no line of sight to it (dmw-r6m-0633 step 166,
    dmw-r4s-1755 step 318). The north corridor packs of leg 2 are pulled by stand pulls.
    The helper grew after the live run's build (see DMW_CLEARANCE_ERR_BASELINE): its new findings are a ratchet count, not zero."""
    import plan_clearance as PC
    errors = []
    if not os.path.exists(DMW_PINS):
        return [f'{os.path.basename(DMW_PINS)} is missing']
    waive = {}
    for line in open(DMW_PINS, encoding='utf-8'):
        if line.startswith('#') or not line.strip() or line.startswith('leg\t'):
            continue
        f = line.rstrip('\n').split('\t')
        if len(f) != 7 or not f[6].strip() or f[5] not in ('lane', 'deferred'):
            errors.append(f'bad pin line: {line.strip()[:80]}')
            continue
        waive[(int(f[0]), int(f[1]), f[2], int(f[3]))] = (float(f[4]), f[6])
    kw = dict(neutral=DMW_NEUTRAL, stand_lane_yd=24.0)
    used = set()
    helper = PC.clearance_errors(steps, units, 429, waive=waive, used_pins=used, **kw)
    if len(helper) > DMW_CLEARANCE_ERR_BASELINE:
        errors.append(f'plan_clearance finds {len(helper)} errors over all legs, more than the {DMW_CLEARANCE_ERR_BASELINE} the plan '
                      'was built against (the dev helper adds the stand-fallback walk and the lane joiner rule)')
        errors += helper[:10]
    for k in sorted(set(waive) - used):
        errors.append(f'stale pin {k}: no finding needs it (delete the line)')
    spawns, _ = P.read_spawns(429)
    guards = {s['guid'] for s in spawns if s['entry'] in (11480, 11483)}
    pulls = {}
    for u in units:
        if int(u['leg']) == 0 and int(u['entry']) in (11480, 11483) and abs(float(u['x']) - 121.2) < 20 and abs(float(u['y']) - 429.1) < 20:
            pulls.setdefault(int(u['seq']), []).append(u)
    # The ring rows in plan order: the catch-all pull that follows them has the wide radius (45), the ring rows 5-8.
    ring = []
    for q in sorted(pulls):
        row = steps[(0, q)]
        if row['kind'] != 'pull' or float(row['radius']) >= 20.0:
            continue
        if len(pulls[q]) > 2:
            errors.append(f'leg 0 seq {q}: a guardian pull row owns {len(pulls[q])} guardians (two at most)')
        guids = {s['guid'] for s in spawns if s['guid'] in guards
                 and any(abs(s['x'] - float(u['x'])) < 0.6 and abs(s['y'] - float(u['y'])) < 0.6 for u in pulls[q])}
        ring.append((q, bool(int(row['flags']) & 8192), guids))
    near_pylon = {s['guid'] for s in spawns if s['guid'] in guards and abs(s['x'] - 121.2) < 20 and abs(s['y'] - 429.1) < 20}
    owned = set()
    if not ring:
        errors.append('leg 0 has no pylon guardian pull row')
    else:
        last_q, last_stand, last_guids = ring[-1]
        for q, stand, guids in ring:
            if not stand and q != last_q:
                errors.append(f'leg 0 seq {q}: a plain guardian pull runs before the room\'s last guardian pull (leg 0 seq '
                              f'{last_q}); only that one may be plain')
            if stand or q == last_q:
                owned |= guids
        if not last_stand:
            earlier = set().union(*(guids for q, _stand, guids in ring if q < last_q))
            left = near_pylon - earlier - last_guids
            if left:
                errors.append(f'leg 0 seq {last_q}: the plain guardian pull runs with {sorted(left)} still alive; every other ring '
                              'guardian must be owned by an earlier row')
    if len(owned & near_pylon) < 8:
        errors.append(f'only {len(owned & near_pylon)} of the 8 pylon guardians are pulled by a leg 0 guardian pull row')
    # leg 2, the north corridor: each of the three packs the walk west used to pass through is owned by a stand pull (flag 8192) whose
    # row centre lies at the named pack, whose unit rows stand on exactly that pack's spawns, and whose stand (the move row right before
    # it, a rest between at most) lies 24-32 yd east of the pack centre (the packs were walked through before)
    by_guid = {s['guid']: s for s in spawns}
    packs = {(61.0, 529.0): {20300136, 20300137, 20084316}, (-20.0, 528.0): {20300141, 20300142, 20300143, 20300144, 20300145},
             (-64.0, 527.0): {20300153, 20300154, 20300155}}
    for (px, py), want in sorted(packs.items()):
        found = False
        for (l, q), r in sorted(steps.items()):
            if l != 2 or r['kind'] != 'pull' or not int(r['flags']) & 8192:
                continue
            if abs(float(r['x']) - px) > 8 or abs(float(r['y']) - py) > 8:
                continue
            rows = [u for u in units if int(u['leg']) == 2 and int(u['seq']) == q]
            got = {g for u in rows for g in by_guid if abs(by_guid[g]['x'] - float(u['x'])) < 0.6 and abs(by_guid[g]['y'] - float(u['y'])) < 0.6
                   and by_guid[g]['entry'] == int(u['entry'])}
            if not want <= got or len(rows) != len(want):
                errors.append(f'leg 2 seq {q}: the stand pull at the pack {px} {py} owns {len(rows)} unit rows, not the pack {sorted(want)}')
                found = True
                continue
            b = q - 1
            while b >= 0 and steps[(2, b)]['kind'] == 'rest':
                b -= 1
            st = steps[(2, b)]
            d = ((float(st['x']) - float(r['x'])) ** 2 + (float(st['y']) - float(r['y'])) ** 2) ** 0.5
            if st['kind'] != 'move' or not 24 <= d <= 32 or float(st['x']) <= px:
                errors.append(f'leg 2 seq {q}: the stand of the pack {px} {py} is {st["kind"]} {d:.1f} yd off (want a move 24-32 yd east)')
            found = True
        if not found:
            errors.append(f'leg 2 has no stand pull at the pack {px} {py} (the walk west passed through it)')
    return errors


DMW_PACK_BEFORE_ILLYANNA_FIX = '2026_12_13_23_tortoisebots_plan_dire_maul_west_pack_before_illyanna.sql'
DMW_PACK_BEFORE_ILLYANNA_TAIL = ' ; pulled before Illyanna, param 50 keeps her off (dmw-r3s-1456)'
DMW_PACK_STAND = (10.0, 528.0, 29.005)
DMW_PACK_SPAWNS = {20300141: 11476, 20300142: 11469, 20300143: 11477, 20300144: 11470, 20300145: 11470}
DMW_ILLYANNA_SPAWN = 20084381
DMW_FERRA_SPAWN = 20300146


def test_dire_maul_west_pack_before_illyanna():
    """The dmw-r3s-1456 segment run (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 137-296): step 293 =
    (2,63) pulled Illyanna Ravenoak 11488 first from the 10.0 528.0 stand and the -20 corridor pack (20300141-20300145) joined
    the fight: three wipes, 17 member deaths, wipe 1's mage to Eldreth Sorcerer 11469 38 s before the tank, the tank and rogue
    to Illyanna and the priest to Skeletal Highborne 11477. Her spawn is 12.2 yd from the pack's 11477 and her lane passes about
    11 yd from the stand; the r1 plan had her first too (dmw-r1s2-0756 steps 250/251: 9 deaths) and dmw-r1s3-0756 killed her
    with 0 deaths once the pack was dead, so the pack is now stand-pulled first with param 50 (no other waypoint patrol within
    50 yd of the stand; her lane is inside that only east of x -37.9). Checks the counts and count line, every other row and
    unit row preserved, the five moved rows, the order and the stand moves, the geometry, the owners at q=(2,66),
    plan_clearance not grown, idempotence and no float key."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_PACK_BEFORE_ILLYANNA_FIX)
    if not os.path.exists(path):
        return [f'{DMW_PACK_BEFORE_ILLYANNA_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    old, old_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'pack_before_illyanna', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    new, units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []
    n_pull = sum(1 for r in new.values() if r['kind'] == 'pull')

    # 1. The counts, and the file's header line.
    got = (len({l for l, _q in new}), len(new), n_pull, len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    if got != (6, 611, 113, 300):
        errors.append(f'the plan is {got}, want 6 legs, 611 steps, 113 pull groups, 300 unit rows')

    # 2. Preservation: every row and unit row outside leg 2 seq 63-67 unchanged; the five are the old rows moved as the table
    #    says, equal in every column except seq, (2,63) param and the two comments; unit rows move with their rows.
    moved = {63: 66, 64: 67, 65: 65, 66: 63, 67: 64}   # new seq -> old seq

    def core(row, drop=('seq',)):
        return {k: v for k, v in row.items() if k not in drop}

    def units_of(rows):
        out = {}
        for u in rows:
            out.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        return out

    old_u, new_u = units_of(old_units), units_of(units)

    def ukey(group):
        return sorted((int(u['idx']), int(u['entry']), round(float(u['x']), 3), round(float(u['y']), 3),
                       round(float(u['z']), 3), u['role'], u['comment']) for u in group)

    five = {(2, s) for s in moved}
    for q in sorted(old):
        if q in five:
            continue
        if q not in new:
            errors.append(f'old leg {q[0]} seq {q[1]} has no row in the new plan')
            continue
        if old[q] != new[q]:
            errors.append(f'old leg {q[0]} seq {q[1]} changed outside the five moved rows')
        if ukey(old_u.get(q, ())) != ukey(new_u.get(q, ())):
            errors.append(f'old leg {q[0]} seq {q[1]} lost or changed its unit rows')
    for nseq, oseq in sorted(moved.items()):
        a, b = old.get((2, oseq)), new.get((2, nseq))
        if a is None or b is None:
            errors.append(f'leg 2 seq {nseq} (old seq {oseq}) is missing')
            continue
        drop = ('seq', 'param', 'comment') if nseq == 63 else ('seq', 'comment') if nseq == 65 else ('seq',)
        if core(a, drop) != core(b, drop):
            errors.append(f'leg 2 seq {nseq} is not the old seq {oseq} row with its own values')
        if ukey(old_u.get((2, oseq), ())) != ukey(new_u.get((2, nseq), ())):
            errors.append(f'leg 2 seq {nseq} did not take the unit rows of old seq {oseq}')
    if int(new[(2, 63)]['param']) != 50:
        errors.append(f'the -20 pack pull param is {new[(2, 63)]["param"]}, want 50')
    if new[(2, 63)]['comment'] != old[(2, 66)]['comment'] + DMW_PACK_BEFORE_ILLYANNA_TAIL:
        errors.append('the -20 pack comment is not the old one plus the migration\'s tail')
    if new[(2, 65)]['comment'] != 'Illyanna stand (the -20 pack dead first: dmw-r1s3-0756, dmw-r3s-1456)':
        errors.append('the stand move before the boss does not carry its new comment')

    # 3. Order: the pull owning the five -20 pack spawns comes before the boss row of 11488; (2,62) and (2,65) are the move
    #    rows at the stand right before the stand-pull rows (2,63) and (2,66); (2,63) param is inside the loader's cap.
    spawns, paths = P.read_spawns(429)
    owner, per_row = PC.owners_of(units, spawns, paths)
    pack_owner = {g: owner.get(g) for g in sorted(DMW_PACK_SPAWNS)}
    boss = new.get((2, 66))
    if boss is None or boss['kind'] != 'boss' or int(boss['entry']) != 11488:
        errors.append(f'leg 2 seq 66 is not the 11488 boss row: {boss}')
    if set(pack_owner.values()) != {(2, 63)}:
        errors.append(f'the five -20 pack spawns are owned by {sorted(str(q) for q in pack_owner.values())}, want (2, 63)')
    if boss is not None and not (2, 63) < (2, 66):
        errors.append('the -20 pack pull does not come before the boss row')
    for seq in (62, 65):
        r = new.get((2, seq))
        if r is None or r['kind'] != 'move' or (float(r['x']), float(r['y']), float(r['z'])) != DMW_PACK_STAND:
            errors.append(f'leg 2 seq {seq} is not the move row at the stand {DMW_PACK_STAND}')
    for seq, kind in ((63, 'pull'), (66, 'boss')):
        r = new.get((2, seq))
        if r is None or r['kind'] != kind or not int(r['flags']) & 8192:
            errors.append(f'leg 2 seq {seq} is not the {kind} stand-pull row')
        before = new.get((2, seq - 1))
        if before is None or before['kind'] != 'move':
            errors.append(f'leg 2 seq {seq} has no move row right before it')
    if not 0 < int(new[(2, 63)]['param']) <= 60:
        errors.append(f'the -20 pack pull param {new[(2, 63)]["param"]} is not 1..60')

    # 4. Geometry (printed): the stand against the pack, the boss, Ferra and her lane, and her spawn against the pack.
    by_guid = {int(s['guid']): s for s in spawns}

    def d2(a, b):
        return math.dist((a[0], a[1]), (b[0], b[1]))

    print('    stand 10.0 528.0 to the -20 pack:')
    for guid in sorted(DMW_PACK_SPAWNS):
        s = by_guid[guid]
        print(f'      {guid} {s["entry"]}: {d2(DMW_PACK_STAND, (s["x"], s["y"])):.2f} yd')
    illy, ferra, pack77 = by_guid[DMW_ILLYANNA_SPAWN], by_guid[DMW_FERRA_SPAWN], by_guid[20300143]
    lane_segs = PC._segments(paths[800843810], closed=True)
    lane_d = min(PC._seg_point_z(DMW_PACK_STAND, a, b, 8.0) for a, b in lane_segs)
    print(f'      Illyanna spawn {d2(DMW_PACK_STAND, (illy["x"], illy["y"])):.2f} yd, Ferra '
          f'{d2(DMW_PACK_STAND, (ferra["x"], ferra["y"])):.2f} yd, lane 800843810 {lane_d:.2f} yd')
    crossing = []
    for a, b in lane_segs:
        ax, ay = a[0], a[1]
        dx, dy = b[0] - ax, b[1] - ay
        fx, fy = ax - DMW_PACK_STAND[0], ay - DMW_PACK_STAND[1]
        aa = dx * dx + dy * dy
        bb = 2 * (fx * dx + fy * dy)
        cc = fx * fx + fy * fy - 50.0 * 50.0
        disc = bb * bb - 4 * aa * cc
        if aa == 0 or disc < 0:
            continue
        for t in ((-bb - math.sqrt(disc)) / (2 * aa), (-bb + math.sqrt(disc)) / (2 * aa)):
            if 0.0 <= t <= 1.0:
                crossing.append(round(ax + t * dx, 2))
    print('      lane x where it is 50 yd from the stand:', sorted(crossing))
    print(f'      Illyanna spawn to the pack\'s 11477 spawn 20300143: '
          f'{d2((illy["x"], illy["y"]), (pack77["x"], pack77["y"])):.2f} yd')

    # 5. Liveness with the helper's own owners at q = (2,66): the five pack spawns are dead (owned by (2,63)); Illyanna and
    #    Ferra belong to the boss row.
    q = (2, 66)
    dead = [g for g in DMW_PACK_SPAWNS if owner.get(g) is None or owner.get(g) > q]
    if dead:
        errors.append(f'the -20 pack spawns {dead} are still alive at q={q}')
    for g, what in ((DMW_ILLYANNA_SPAWN, 'Illyanna'), (DMW_FERRA_SPAWN, 'Ferra')):
        if owner.get(g) != q:
            errors.append(f'{what} spawn {g} is owned by {owner.get(g)}, want {q}')
    print('    owners at (2,66): pack', pack_owner, 'Illyanna/Ferra', owner.get(DMW_ILLYANNA_SPAWN),
          owner.get(DMW_FERRA_SPAWN), 'boss row units', per_row.get((2, 66)))

    # 6. plan_clearance on the rows this file changes: the counts may not grow.
    scope = PC.scope_rows((2, 55, 75))
    old_f = PC.clearance_findings(old, old_units, 429, neutral=DMW_NEUTRAL, scope=scope)
    new_f = PC.clearance_findings(new, units, 429, neutral=DMW_NEUTRAL, scope=scope)
    print(f'    plan_clearance scoped (2,55,75): old {len(old_f)} findings, new {len(new_f)} findings')
    for f in new_f:
        print('     ', f.text)
    if len(new_f) > len(old_f):
        errors.append(f'plan_clearance finds {len(new_f)} on the new rows, more than the {len(old_f)} before the file')

    # 7. Idempotence, the rows the plan loads, and no statement keyed on a float column.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != twice_r or sorted(map(str, once_u)) != sorted(map(str, twice_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    if once_r != new:
        errors.append('the migration does not leave the rows the plan loads')
    if sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the unit rows the plan loads')
    for stmt in _split_sql_statements(text):
        if not re.match(r'^(DELETE\s+FROM|UPDATE)\s+', stmt, re.I):
            continue
        where = _split_outside(stmt, r"\s+WHERE\s+")[-1]
        for clause in _where_clauses(where):
            c = clause.strip()
            if DMW_FLOAT_KEY.fullmatch(c):
                errors.append(f'the migration keys a statement on the FLOAT column equality {c!r}')
            elif not re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*(?:=|>=|BETWEEN\s+\d+\s+AND)\s*(?:'[a-z_]+'|\d+)", c):
                errors.append(f'the migration keys a statement on {c!r}, not on plan/leg/seq alone')
    return errors


DMW_EAST_GALLERY_WALK_FIX = '2026_12_13_27_tortoisebots_plan_dire_maul_west_east_gallery_walk.sql'
# The four leg 2 walk rows the file moves: seq -> (x, y, z), the (2,103)/(2,104) points of the 332-334 walk.
DMW_EAST_GALLERY_WALK_ROWS = {122: (124.8, 539.2, 29.83), 123: (66.881, 538.626, 28.682),
                              129: (66.881, 538.626, 28.682), 130: (124.8, 539.2, 29.83)}
DMW_EAST_GALLERY_WALK_COMMENTS = {
    'west': 'east gallery walk west: the south line, 25 yd or more off pull groups 8 and 9 (dmw-r4s-1755 step 360)',
    'back': 'east gallery walk back: the south line, 25 yd or more off pull groups 8 and 9 (dmw-r4s-1755 step 360: 16.9 yd, 3 wipes)'}
DMW_EAST_GALLERY_WALK_SEQ_COMMENT = {122: 'west', 123: 'west', 129: 'back', 130: 'back'}
DMW_EAST_GALLERY_GROUPS = {(3, 21), (3, 22)}   # the two packs alive on the gallery's north side through leg 2
DMW_EAST_GALLERY_WALK_YD = 25.0
# The old minima of the two walks the run used (dmw-r4s-1755 step 360: 16.9 yd from 11477 20300134, the west walk 19.3 yd).
DMW_EAST_GALLERY_OLD_YD = {((2, 122), (2, 123)): 19.3, ((2, 129), (2, 130)): 16.9}
# The walks: (from, to) rows of the (2,121)->(2,122)->(2,123)->(2,124) west walk and the (2,128)->...->(2,131) back walk.
DMW_EAST_GALLERY_WALKS = [((2, 121), (2, 122)), ((2, 122), (2, 123)), ((2, 123), (2, 124)),
                          ((2, 128), (2, 129)), ((2, 129), (2, 130)), ((2, 130), (2, 131))]
# The ten spawns of the two packs, as the helper's owners find them: guid -> (leg, seq) of the row that pulls it.
DMW_EAST_GALLERY_SPAWNS = {20084310: (3, 21), 20300129: (3, 21), 20300131: (3, 21), 20300132: (3, 21), 20300147: (3, 21),
                           20084309: (3, 22), 20084313: (3, 22), 20300133: (3, 22), 20300134: (3, 22), 20300135: (3, 22)}


def _dmw_flat_seg_yd(p, a, b):
    """Flat (2D) distance from point p to segment a-b."""
    ax, ay = a[0], a[1]
    dx, dy = b[0] - ax, b[1] - ay
    ln = dx * dx + dy * dy
    t = 0.0 if ln == 0 else max(0.0, min(1.0, ((p[0] - ax) * dx + (p[1] - ay) * dy) / ln))
    return math.hypot(p[0] - (ax + t * dx), p[1] - (ay + t * dy))


def test_dire_maul_west_east_gallery_walk():
    """The dmw-r4s-1755 segment run (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 137-360): step 360, the
    walk (2,129) -> (2,130) back along the east upper gallery, passed 16.9 yd from 11477 20300134 of pull group 9 (and about 20
    yd from group 8), the party was pulled and three death rounds followed (Eldreth Sorcerer 11470 x9, Eldreth Seether 11469 x4,
    Rotting Highborne 11477 x1, deaths at x 84-113 y 547-573 inside both packs' spots), then a back-off pause and a wipe-loop
    pause at step 361 stopped the run (28 member deaths, 6 pauses). The westward walk (2,122) -> (2,123) passes 19.3 yd from the
    same unit. Both packs stand on the gallery's north side until leg 3, where (3,21) and (3,22) own them. The eastward walk
    332-334 keeps 27.2 / 25.3 / 35.4 yd on the south line and went through with 0 deaths; the four rows take that line. Checks
    the counts and count line, every other row and unit row preserved, the four moved rows, the 25 yd floor of both walk
    polylines against the ten units (old 19.3 and 16.9 yd prove the check bites), the owners at leg 3, plan_clearance not grown
    on (2,115,135), the clearance ratchets, idempotence and no float key."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_EAST_GALLERY_WALK_FIX)
    if not os.path.exists(path):
        return [f'{DMW_EAST_GALLERY_WALK_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west', skip=('gallery_order', 'no_hall_detour_r8', 'group19_opening_r10'))
    old, old_units = final_plan('dire_maul_west', skip=('gallery_order', 'east_gallery_walk', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []
    n_pull = sum(1 for r in rows.values() if r['kind'] == 'pull')

    # 1. The counts, and the file's header line.
    got = (len({l for l, _q in rows}), len(rows), n_pull, len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    if got != (6, 611, 113, 300):
        errors.append(f'the plan is {got}, want 6 legs, 611 steps, 113 pull groups, 300 unit rows')

    # 2. Preservation: every other row and every unit row unchanged; the four only x, y, z and comment, equal to the table.
    moved = {(2, s) for s in DMW_EAST_GALLERY_WALK_ROWS}
    for q in sorted(set(old) | set(rows)):
        a, b = old.get(q), rows.get(q)
        if a is None or b is None:
            errors.append(f'leg {q[0]} seq {q[1]} is in one plan only')
            continue
        if q not in moved:
            if a != b:
                errors.append(f'leg {q[0]} seq {q[1]} changed outside the four moved rows')
            continue
        if {k: v for k, v in a.items() if k not in ('x', 'y', 'z', 'comment')} != \
                {k: v for k, v in b.items() if k not in ('x', 'y', 'z', 'comment')}:
            errors.append(f'leg 2 seq {q[1]} changed a column other than x, y, z and comment')
        want = DMW_EAST_GALLERY_WALK_ROWS[q[1]]
        if (float(b['x']), float(b['y']), float(b['z'])) != want:
            errors.append(f'leg 2 seq {q[1]} is at {(b["x"], b["y"], b["z"])}, want {want}')
        if b['comment'] != DMW_EAST_GALLERY_WALK_COMMENTS[DMW_EAST_GALLERY_WALK_SEQ_COMMENT[q[1]]]:
            errors.append(f'leg 2 seq {q[1]} does not carry its new comment')
    if sorted(map(str, old_units)) != sorted(map(str, units)):
        errors.append('the file changes a unit row, but it writes step rows only')

    # 3. Geometry, flat: every segment of both walk polylines keeps 25 yd or more off the ten units of groups 8 and 9.
    spawns, paths = P.read_spawns(429)
    gallery = [(int(u['entry']), float(u['x']), float(u['y'])) for u in units
               if (int(u['leg']), int(u['seq'])) in DMW_EAST_GALLERY_GROUPS]
    if len(gallery) != len(DMW_EAST_GALLERY_SPAWNS):
        errors.append(f'{len(gallery)} unit rows in pull groups (3,21)/(3,22), want {len(DMW_EAST_GALLERY_SPAWNS)}')

    def at(row):
        return (float(row['x']), float(row['y']), float(row['z']))

    print('    walk segment minima to the ten units of groups 8 and 9 (flat yd): old -> new')
    for a_key, b_key in DMW_EAST_GALLERY_WALKS:
        a_old, b_old, a_new, b_new = at(old[a_key]), at(old[b_key]), at(rows[a_key]), at(rows[b_key])
        d_old = min(_dmw_flat_seg_yd((e[1], e[2]), a_old, b_old) for e in gallery)
        d_new = min(_dmw_flat_seg_yd((e[1], e[2]), a_new, b_new) for e in gallery)
        print(f'      {a_key} -> {b_key}: old {d_old:.1f} yd, new {d_new:.1f} yd')
        if d_new < DMW_EAST_GALLERY_WALK_YD:
            errors.append(f'the walk {a_key} -> {b_key} passes {d_new:.1f} yd from groups 8/9 (want '
                          f'{DMW_EAST_GALLERY_WALK_YD:.0f} or more)')
    for (a_key, b_key), want in sorted(DMW_EAST_GALLERY_OLD_YD.items()):
        d_old = min(_dmw_flat_seg_yd((e[1], e[2]), at(old[a_key]), at(old[b_key])) for e in gallery)
        if abs(d_old - want) > 0.15 or d_old >= DMW_EAST_GALLERY_WALK_YD:
            errors.append(f'the old walk {a_key} -> {b_key} reads {d_old:.1f} yd, want the run\'s {want:.1f} yd '
                          '(below the 25 yd floor)')
    print('    moved rows:')
    for seq in sorted(DMW_EAST_GALLERY_WALK_ROWS):
        a, b = old[(2, seq)], rows[(2, seq)]
        print(f'      (2,{seq}): {a["x"]} {a["y"]} {a["z"]} -> {b["x"]} {b["y"]} {b["z"]}')

    # 4. Liveness with the helper's own owners: the ten spawns are the units of (3,21) and (3,22), so both packs are alive
    #    through leg 2 (a spawn with no owner would be alive too; the point is which row pulls it).
    owner, _per_row = PC.owners_of(units, spawns, paths)
    for guid, key in sorted(DMW_EAST_GALLERY_SPAWNS.items()):
        if owner.get(guid) != key:
            errors.append(f'spawn {guid} is owned by {owner.get(guid)}, want {key}')
    print('    owners of the ten spawns:', {g: owner.get(g) for g in sorted(DMW_EAST_GALLERY_SPAWNS)})

    # 5. plan_clearance on the rows this file changes (the walk tier is 15 yd there, so it missed step 360): no more findings.
    scope = PC.scope_rows((2, 115, 135))
    old_f = PC.clearance_findings(old, old_units, 429, neutral=DMW_NEUTRAL, scope=scope)
    new_f = PC.clearance_findings(rows, units, 429, neutral=DMW_NEUTRAL, scope=scope)
    print(f'    plan_clearance scoped (2,115,135): old {len(old_f)} findings, new {len(new_f)} findings')
    for f in new_f:
        print('     ', f.text)
    if len(new_f) > len(old_f):
        errors.append(f'plan_clearance finds {len(new_f)} on the new rows, more than the {len(old_f)} before the file')
    for label, found in (('all legs', dmw_clearance_errors(rows, units)),
                         ('leg 0 of the loaded plan', dmw_protector_errors(rows, units))):
        print(f'    clearance ratchet ({label}): {len(found)} errors')
        if found:
            errors.append(f'the clearance ratchet fails ({label}): {found[:5]}')

    # 6. Idempotence and the keys: four UPDATEs on (plan, leg, seq, kind), never a FLOAT column.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != rows:
        errors.append('the migration does not leave the rows the plan loads')
    if sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the unit rows the plan loads')
    if twice_r != once_r or sorted(map(str, twice_u)) != sorted(map(str, once_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    n_upd = 0
    for stmt in _split_sql_statements(text):
        if not re.match(r'^UPDATE\s+', stmt, re.I):
            continue
        n_upd += 1
        where = _split_outside(stmt, r"\s+WHERE\s+")[-1]
        for clause in _where_clauses(where):
            c = clause.strip()
            if DMW_FLOAT_KEY.fullmatch(c):
                errors.append(f'the migration keys a statement on the FLOAT column equality {c!r}')
            elif not re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*=\s*(?:'[a-z_]+'|\d+)", c):
                errors.append(f'the migration keys a statement on {c!r}, not on plan/leg/seq/kind alone')
    if n_upd != len(DMW_EAST_GALLERY_WALK_ROWS):
        errors.append(f'the migration writes {n_upd} statements, want {len(DMW_EAST_GALLERY_WALK_ROWS)} UPDATEs')
    return errors


DMW_GALLERY_ORDER_FIX = '2026_12_13_29_tortoisebots_plan_dire_maul_west_gallery_order.sql'
# The five leg 2 rows the file rewrites: seq -> (kind, (x, y, z)), and the old row each copies (seq aside, comment aside).
DMW_GALLERY_ORDER_ROWS = {124: ('pull', (3.7, 564.22, 28.61)), 125: ('move', (-21.333, 554.667, 28.682)),
                          126: ('pull', (-47.2, 562.24, 28.61)), 127: ('move', (-38.238, 556.185, 28.725)),
                          128: ('move', (-21.333, 554.667, 28.682))}
DMW_GALLERY_ORDER_FROM = {124: (2, 128), 125: (2, 124), 126: (2, 125), 127: (2, 127), 128: (2, 124)}
DMW_GALLERY_ORDER_COMMENTS = {
    124: 'pull group 16 first, walked in from the east (dmw-r5s-2013 step 354: the walk to group 15 passed 11.0 yd from it and fought it)',
    125: 'approach path',
    126: 'pull group 15',
    127: 'walk back east from group 15',
    128: 'walk back east: the group 15 approach point, then the r5 south line'}
# The walks with their floors: (from, to, yd). The (2,124) -> (2,125) approach ends at the group 15 approach point, as before.
DMW_GALLERY_ORDER_WALKS = [((2, 122), (2, 123), 25.0), ((2, 123), (2, 124), 25.0), ((2, 124), (2, 125), 21.0),
                           ((2, 126), (2, 127), 25.0), ((2, 127), (2, 128), 25.0), ((2, 128), (2, 129), 25.0),
                           ((2, 129), (2, 130), 25.0)]
DMW_GALLERY_ORDER_GROUP15 = {20300130, 20084318, 20084321, 20300048, 20300148}   # the five of old (2,125), now (2,126)
DMW_GALLERY_ORDER_GROUP16 = {20300140, 20300139, 20300138}                        # the three of old (2,128), now (2,124)
# The listed minima the plan is built for: the group 16 walk keeps 45.9 yd off group 15 and 27.0 off groups 8/9; the approach
# keeps 21.5 off group 15; the walk back keeps 27.2 off groups 8/9. The old (2,123) -> (2,124) walk passes group 16 at 11.0.
DMW_GALLERY_ORDER_YD = {((2, 123), (2, 124)): 27.0, ((2, 124), (2, 125)): 21.5, ((2, 128), (2, 129)): 27.2}
DMW_GALLERY_ORDER_OLD_YD = 11.0


def test_dire_maul_west_gallery_order():
    """The dmw-r5s-2013 segment run (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 352-425): step 354, the
    walk (2,123) -> (2,124) west, passed 11.0 yd from the Darter 20300140 of pull group 16 (14.5 from 20300139, 16.1 from
    20300138), which stands alive until its own pull at step 358, and fought it; step 355's wipe came from the (2,63) pack the
    segment's prekill did not reach, a segment artifact. The party walking west meets group 16 first, so leg 2 seq 124-128 now
    pull group 16 from the east, walk to the old group-15 approach point, pull group 15 and walk back east. Checks the counts and
    count line, every other row and unit row preserved, the five rows' sources and comments, the 25 yd floor of the walks (21.0
    on the group 15 approach; old 11.0 proves the check bites), plan_clearance not grown on (2,115,135), the clearance ratchets,
    idempotence and no float key."""
    path = os.path.join(ROOT, 'sql', 'world', DMW_GALLERY_ORDER_FIX)
    if not os.path.exists(path):
        return [f'{DMW_GALLERY_ORDER_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west', skip=('no_hall_detour_r8', 'group19_opening_r10'))
    old, old_units = final_plan('dire_maul_west', skip=('gallery_order', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The counts, and the file's header line.
    got = (len({l for l, _q in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    if got != (6, 611, 113, 300):
        errors.append(f'the plan is {got}, want 6 legs, 611 steps, 113 pull groups, 300 unit rows')

    # 2. Preservation: every other row and unit row identical; each new row is its old row but for seq and comment.
    moved = {s for s in DMW_GALLERY_ORDER_ROWS}
    for q in sorted(set(old) | set(rows)):
        a, b = old.get(q), rows.get(q)
        if q[0] == 2 and q[1] in moved:
            continue
        if a is None or b is None:
            errors.append(f'leg {q[0]} seq {q[1]} is in one plan only')
        elif a != b:
            errors.append(f'leg {q[0]} seq {q[1]} changed outside the five rows')

    def without(row, cols):
        return {k: v for k, v in row.items() if k not in cols}

    for seq, old_key, cols in ((124, (2, 128), ('seq', 'comment')), (126, (2, 125), ('seq', 'comment'))):
        b, a = rows[(2, seq)], old[old_key]
        if without(b, cols) != without(a, cols):
            errors.append(f'leg 2 seq {seq} is not old {old_key} in every column but seq and comment')
        if b['kind'] != DMW_GALLERY_ORDER_ROWS[seq][0]:
            errors.append(f'leg 2 seq {seq} is a {b["kind"]}, want a {DMW_GALLERY_ORDER_ROWS[seq][0]}')
    for seq in (125, 127, 128):
        b, a = rows[(2, seq)], old[DMW_GALLERY_ORDER_FROM[seq]]
        if b['kind'] != 'move':
            errors.append(f'leg 2 seq {seq} is a {b["kind"]}, want a move')
        if tuple(float(b[c]) for c in 'xyz') != tuple(float(a[c]) for c in 'xyz'):
            errors.append(f'leg 2 seq {seq} is not at old {DMW_GALLERY_ORDER_FROM[seq]}\'s point')
        if seq != 127 and without(b, ('seq', 'comment', 'x', 'y', 'z')) != without(a, ('seq', 'comment', 'x', 'y', 'z')):
            errors.append(f'leg 2 seq {seq} changed a column other than its point and comment')
    for seq, want in DMW_GALLERY_ORDER_ROWS.items():
        if (float(rows[(2, seq)]['x']), float(rows[(2, seq)]['y']), float(rows[(2, seq)]['z'])) != want[1]:
            errors.append(f'leg 2 seq {seq} is at {(rows[(2, seq)]["x"], rows[(2, seq)]["y"], rows[(2, seq)]["z"])}, '
                          f'want {want[1]}')
        if rows[(2, seq)]['comment'] != DMW_GALLERY_ORDER_COMMENTS[seq]:
            errors.append(f'leg 2 seq {seq} does not carry its new comment')

    def unit_key(u, drop=()):
        return tuple(sorted((k, v) for k, v in u.items() if k not in drop))

    inside = lambda u: int(u['leg']) == 2 and 124 <= int(u['seq']) <= 128
    if sorted(map(str, (u for u in old_units if not inside(u)))) != sorted(map(str, (u for u in units if not inside(u)))):
        errors.append('a unit row outside leg 2 seq 124-128 changed')
    for seq, old_key in ((124, (2, 128)), (126, (2, 125))):
        a = sorted(unit_key(u, ('seq',)) for u in old_units if (int(u['leg']), int(u['seq'])) == old_key)
        b = sorted(unit_key(u, ('seq',)) for u in units if (int(u['leg']), int(u['seq'])) == (2, seq))
        if a != b:
            errors.append(f'the unit rows of leg 2 seq {seq} are not old {old_key}\'s (seq aside)')

    # 3. Geometry, flat, against every unit on the walk's floor still alive when it runs: the owner is later than the walk's
    #    target row (an unowned spawn is alive all plan), DMW_NEUTRAL left out, the target pull's own units are its pack.
    #    Groups 8/9 (leg 3), group 16 and group 15 are the packs this stretch meets, and the listed minima are theirs.
    spawns, paths = P.read_spawns(429)
    by_guid = {s['guid']: s for s in spawns}
    gallery = set(DMW_EAST_GALLERY_SPAWNS) | DMW_GALLERY_ORDER_GROUP15 | DMW_GALLERY_ORDER_GROUP16
    missing = sorted(g for g in gallery if g not in by_guid)
    if missing:
        errors.append(f'spawn(s) {missing} not on map 429')
    owner_new, per_new = PC.owners_of(units, spawns, paths, roam_yd=15.0)
    owner_old, per_old = PC.owners_of(old_units, spawns, paths, roam_yd=15.0)

    def at(row):
        return (float(row['x']), float(row['y']), float(row['z']))

    def min_yd(steps, owner, per_row, a_key, b_key, gids=None):
        """Flat yd from the walk to every unit on its floor still alive at its target row (an unowned spawn is alive for the
        whole plan, as plan_clearance reads it); the target pull's own units are its pack, not a risk."""
        tgt = b_key
        own = set(per_row.get(tgt, ())) if steps[tgt]['kind'] == 'pull' else set()
        floor = at(steps[a_key])[2]
        origin = spawns if gids is None else [by_guid[g] for g in gids if g in by_guid]
        pts = [s for s in origin if s['guid'] not in own and s['entry'] not in DMW_NEUTRAL and abs(s['z'] - floor) <= 8.0
               and (owner.get(s['guid']) is None or owner[s['guid']] > tgt)]
        if not pts:
            return None
        return min(_dmw_flat_seg_yd((s['x'], s['y']), at(steps[a_key]), at(steps[b_key])) for s in pts)

    print('    leg 2 seq 122-131 (x y z old -> new):')
    for seq in range(122, 132):
        a, b = old.get((2, seq)), rows.get((2, seq))
        print(f'      (2,{seq}) ' + ('missing' if a is None or b is None else
                                     f'{a["x"]} {a["y"]} {a["z"]} -> {b["x"]} {b["y"]} {b["z"]}'))
    print('    walk minima old -> new (flat yd; every living unit on the walk\'s floor):')
    def show(d):
        return 'none' if d is None else f'{d:.1f} yd'
    for a_key, b_key, floor in DMW_GALLERY_ORDER_WALKS:
        d_old = min_yd(old, owner_old, per_old, a_key, b_key)
        d_new = min_yd(rows, owner_new, per_new, a_key, b_key)
        print(f'      {a_key} -> {b_key}: old {show(d_old)}, new {show(d_new)} (floor {floor:.0f})')
        if d_new is None or d_new < floor:
            errors.append(f'the walk {a_key} -> {b_key} passes {d_new} yd from the living units (want {floor:.0f} or more)')
    groups = (('groups 8/9', set(DMW_EAST_GALLERY_SPAWNS)), ('group 15', DMW_GALLERY_ORDER_GROUP15),
              ('group 16', DMW_GALLERY_ORDER_GROUP16))
    print('    listed minima to each pack:')
    for a_key, b_key in (((2, 123), (2, 124)), ((2, 124), (2, 125)), ((2, 128), (2, 129))):
        for label, gids in groups:
            d = min_yd(rows, owner_new, per_new, a_key, b_key, gids)
            if d is not None:
                print(f'      {a_key} -> {b_key} to {label}: {d:.1f} yd')
    for (a_key, b_key), want in sorted(DMW_GALLERY_ORDER_YD.items()):
        d = min_yd(rows, owner_new, per_new, a_key, b_key, gallery)
        if d is None or d < want - 0.1:
            errors.append(f'the walk {a_key} -> {b_key} keeps {d} yd, below the {want:.1f} yd the rows are built for')
    d15 = min_yd(rows, owner_new, per_new, (2, 123), (2, 124), DMW_GALLERY_ORDER_GROUP15)
    if d15 is None or d15 < 45.9 - 0.1:
        errors.append(f'the walk (2,123) -> (2,124) passes {d15} yd from group 15, want 45.9')
    d89 = min_yd(rows, owner_new, per_new, (2, 123), (2, 124), set(DMW_EAST_GALLERY_SPAWNS))
    if d89 is None or d89 < 27.0 - 0.1:
        errors.append(f'the walk (2,123) -> (2,124) passes {d89} yd from groups 8/9, want 27.0')
    d15b = min_yd(rows, owner_new, per_new, (2, 124), (2, 125), DMW_GALLERY_ORDER_GROUP15)
    if d15b is None or d15b < 21.5 - 0.1:
        errors.append(f'the approach (2,124) -> (2,125) passes {d15b} yd from group 15, want 21.5')
    d89c = min_yd(rows, owner_new, per_new, (2, 128), (2, 129), set(DMW_EAST_GALLERY_SPAWNS))
    if d89c is None or d89c < 27.2 - 0.1:
        errors.append(f'the walk back (2,128) -> (2,129) passes {d89c} yd from groups 8/9, want 27.2')
    d_old16 = min_yd(old, owner_old, per_old, (2, 123), (2, 124), DMW_GALLERY_ORDER_GROUP16)
    if d_old16 is None or abs(d_old16 - DMW_GALLERY_ORDER_OLD_YD) > 0.15 or d_old16 >= 25.0:
        errors.append(f'the old walk (2,123) -> (2,124) reads {d_old16} yd from group 16, want the run\'s 11.0 yd '
                      '(below the 25 yd floor)')

    # 4. plan_clearance on the rows this file changes (the walk tier is 15 yd there, so it missed step 354): no more findings.
    scope = PC.scope_rows((2, 115, 135))
    old_f = PC.clearance_findings(old, old_units, 429, neutral=DMW_NEUTRAL, scope=scope)
    new_f = PC.clearance_findings(rows, units, 429, neutral=DMW_NEUTRAL, scope=scope)
    print(f'    plan_clearance scoped (2,115,135): old {len(old_f)} findings, new {len(new_f)} findings')
    for f in new_f:
        print('     ', f.text)
    if len(new_f) > len(old_f):
        errors.append(f'plan_clearance finds {len(new_f)} on the new rows, more than the {len(old_f)} before the file')
    for label, found in (('all legs', dmw_clearance_errors(rows, units)),
                         ('leg 0 of the loaded plan', dmw_protector_errors(rows, units))):
        print(f'    clearance ratchet ({label}): {len(found)} errors')
        if found:
            errors.append(f'the clearance ratchet fails ({label}): {found[:5]}')

    # 5. Idempotence and the keys: the deletes are keyed by (plan, leg, seq range), never a FLOAT column.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != rows:
        errors.append('the migration does not leave the rows the plan loads')
    if sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the unit rows the plan loads')
    if twice_r != once_r or sorted(map(str, twice_u)) != sorted(map(str, once_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    for stmt in _split_sql_statements(text):
        if not re.match(r'^(DELETE\s+FROM|UPDATE)\s+', stmt, re.I):
            continue
        where = _split_outside(stmt, r"\s+WHERE\s+")[-1]
        for clause in _where_clauses(where):
            c = clause.strip()
            if DMW_FLOAT_KEY.fullmatch(c):
                errors.append(f'the migration keys a statement on the FLOAT column equality {c!r}')
            elif not re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*(?:=|>=|BETWEEN\s+\d+\s+AND)\s*(?:'[a-z_]+'|\d+)", c):
                errors.append(f'the migration keys a statement on {c!r}, not on plan/leg/seq alone')
    return errors


DMW_PYLON_LAST_PULLS_FIX = '2026_12_14_59_tortoisebots_plan_dire_maul_west_pylon_last_pulls.sql'
# The five leg 0 rows the file rewrites: seq -> (kind, (x, y, z)); the old row each one copies (seq and comment aside).
DMW_PYLON_LAST_PULLS_ROWS = {165: ('move', (121.0, 444.0, 28.963)), 166: ('pull', (126.092, 416.945, 28.684)),
                             167: ('rest', (121.0, 444.0, 28.963)), 168: ('move', (121.0, 445.0, 28.932)),
                             169: ('pull', (112.869, 420.284, 28.684))}
DMW_PYLON_LAST_PULLS_FROM = {165: 168, 166: 169, 167: 167, 168: 165, 169: 166}
DMW_PYLON_LAST_PULLS_COMMENTS = {
    165: 'pull stand for the S guardian (pulled clean from here in dmw-r4s-1755)',
    166: 'pylon guardian S 11483, stand pull from the stand before it (24-28 yd from it, 24 yd or more from every other living '
         'guardian), alone ; pulled before the W pair (dmw-r6m-0633 step 166)',
    167: 'rest to the full lines before the W pair',
    168: 'waiting point for the W pair: it sees no 11480 (dmw-r3s/r4s/r6m step 166, step-off 18.3 yd), so the tank opens from '
         'first sight',
    169: 'pylon guardian W pair: plain pull, the last ring guardians alive; the stand 121.0 445.0 has no line of sight to 11480 '
         '(dmw-r6m-0633 step 166), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)'}
DMW_PYLON_LAST_PULLS_WEST_COMMENT = (
    'pylon guardian r5 (20084223): plain pull, the last ring guardian alive; the stand -104.5 446.5 has no line of sight to it '
    '(dmw-r4s-1755 step 318, step-off 12.2 yd), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)')


def test_dire_maul_west_pylon_last_pulls():
    """The pylon rooms' last guardian pulls run plainly because their stands have no line of sight to them: dmw-r6m-0633 step 166
    paused on the leg 0 W pair ("the tank's first point with a line of sight is 18.3 yd off the stand, more than 8.0 yd"),
    dmw-r4s-1755 step 318 on the leg 2 r5 guardian (12.2 yd), and no row value moves the constant kStandPullStepOffYd = 8.0. The S
    guardian is pulled first from the old (0,168) stand, which pulled it clean in dmw-r4s-1755; the W pair then pulls plainly from
    the old (0,165) waiting point, and the leg 2 r5 guardian likewise, as the last ring guardians alive. Checks the counts and
    count line, every other row and unit row preserved, each row's source and comment, the dropped stand flag and param, the plain
    pulls' shape (a move before them), the guardians' owners, the clearance ratchets, idempotence and no float key."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_PYLON_LAST_PULLS_FIX)
    if not os.path.exists(path):
        return [f'{DMW_PYLON_LAST_PULLS_FIX} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west', skip=('no_hall_detour_r8', 'group19_opening_r10'))
    old, old_units = final_plan('dire_maul_west', skip=('pylon_last_pulls', 'no_hall_detour_r8', 'group19_opening_r10'))
    errors = []

    # 1. The counts, and the file's header line.
    got = (len({l for l, _q in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    if got != (6, 611, 113, 300):
        errors.append(f'the plan is {got}, want 6 legs, 611 steps, 113 pull groups, 300 unit rows')

    # 2. Preservation: every row and unit row outside the six rewritten rows is identical.
    changed = {(0, s) for s in DMW_PYLON_LAST_PULLS_ROWS} | {(2, 88)}
    for q in sorted(set(old) | set(rows)):
        if q in changed:
            continue
        if old.get(q) != rows.get(q):
            errors.append(f'leg {q[0]} seq {q[1]} changed outside the rewritten rows')

    def without(row, cols):
        return {k: v for k, v in row.items() if k not in cols}

    # 3. Each new row is its source row: kind and point from the table, the source's columns (seq and comment aside), the comment.
    for seq, old_seq in sorted(DMW_PYLON_LAST_PULLS_FROM.items()):
        b = rows[(0, seq)]
        if b['kind'] != DMW_PYLON_LAST_PULLS_ROWS[seq][0]:
            errors.append(f'leg 0 seq {seq} is a {b["kind"]}, want a {DMW_PYLON_LAST_PULLS_ROWS[seq][0]}')
        if (float(b['x']), float(b['y']), float(b['z'])) != DMW_PYLON_LAST_PULLS_ROWS[seq][1]:
            errors.append(f'leg 0 seq {seq} is at {(b["x"], b["y"], b["z"])}, want {DMW_PYLON_LAST_PULLS_ROWS[seq][1]}')
        if b['comment'] != DMW_PYLON_LAST_PULLS_COMMENTS[seq]:
            errors.append(f'leg 0 seq {seq} does not carry its new comment')
    # 166 keeps the old (0,169) stand pull column for column.
    if without(rows[(0, 166)], ('seq', 'comment')) != without(old[(0, 169)], ('seq', 'comment')):
        errors.append('leg 0 seq 166 is not the old (0,169) stand pull in every column but seq and comment')
    # 169 is the old (0,166) pair pull without the stand flag and its param.
    if without(rows[(0, 169)], ('seq', 'comment', 'flags', 'param')) != \
            without(old[(0, 166)], ('seq', 'comment', 'flags', 'param')):
        errors.append('leg 0 seq 169 changed a column other than seq, comment, flags and param')
    # 165 and 168 are the old moves at their points; 167 keeps the old rest's columns but its point.
    for seq in (165, 168):
        if without(rows[(0, seq)], ('seq', 'comment')) != without(old[(0, DMW_PYLON_LAST_PULLS_FROM[seq])], ('seq', 'comment')):
            errors.append(f'leg 0 seq {seq} is not its source row in every column but seq and comment')
    if without(rows[(0, 167)], ('x', 'y', 'z', 'comment')) != without(old[(0, 167)], ('x', 'y', 'z', 'comment')):
        errors.append('leg 0 seq 167 changed a column other than its point and comment')
    # (2,88) keeps everything but the stand flag, its param and the comment.
    if without(rows[(2, 88)], ('comment', 'flags', 'param')) != without(old[(2, 88)], ('comment', 'flags', 'param')) or \
            (int(rows[(2, 88)]['flags']), int(rows[(2, 88)]['param'])) != (0, 0):
        errors.append('leg 2 seq 88 is not the old row but for the dropped stand flag and param')
    if rows[(2, 88)]['comment'] != DMW_PYLON_LAST_PULLS_WEST_COMMENT:
        errors.append('leg 2 seq 88 does not carry its new comment')

    # 4. The plain pulls: no stand flag, no param, a move right before them (not a stand); the S pull keeps its stand pull.
    if (int(rows[(0, 169)]['flags']), int(rows[(0, 169)]['param']), str(rows[(0, 169)]['entries'])) != (0, 0, '11483,11480'):
        errors.append('leg 0 seq 169 is not a plain pull of 11483,11480 (flags/param/entries)')
    if rows[(0, 168)]['kind'] != 'move' or rows[(0, 169)]['kind'] != 'pull':
        errors.append('leg 0 seq 168 -> 169 is not a move into a plain pull')
    if (int(rows[(0, 166)]['flags']), int(rows[(0, 166)]['param'])) != (8192, 25):
        errors.append('leg 0 seq 166 is not a stand pull (flags 8192, param 25)')
    if rows[(0, 165)]['kind'] != 'move' or int(rows[(0, 165)]['flags']) != 0:
        errors.append('leg 0 seq 165 is not the plain move before the (0,166) stand pull')
    if (int(rows[(0, 169)]['flags']), int(rows[(0, 169)]['param'])) != (0, 0) or \
            (int(rows[(2, 88)]['flags']), int(rows[(2, 88)]['param'])) != (0, 0):
        errors.append('a plain guardian pull still carries the stand flag or its param')

    # 5. The unit rows are re-keyed with their rows: nothing else moves, the stand pulls keep theirs.
    inside = lambda u: ((int(u['leg']) == 0 and 165 <= int(u['seq']) <= 169) or (int(u['leg']) == 2 and int(u['seq']) == 88))
    if sorted(map(str, (u for u in old_units if not inside(u)))) != sorted(map(str, (u for u in units if not inside(u)))):
        errors.append('a unit row outside leg 0 seq 165-169 and leg 2 seq 88 changed')

    def unit_key(u, drop=()):
        return tuple(sorted((k, v) for k, v in u.items() if k not in drop))

    for new_key, old_key in (((0, 166), (0, 169)), ((0, 169), (0, 166)), ((2, 88), (2, 88))):
        a = sorted(unit_key(u, ('seq',)) for u in old_units if (int(u['leg']), int(u['seq'])) == old_key)
        b = sorted(unit_key(u, ('seq',)) for u in units if (int(u['leg']), int(u['seq'])) == new_key)
        if a != b:
            errors.append(f'the unit rows of leg {new_key[0]} seq {new_key[1]} are not old leg {old_key[0]} seq {old_key[1]}\'s '
                          '(seq aside)')
    for seq in (165, 167, 168):
        if any(int(u['leg']) == 0 and int(u['seq']) == seq for u in units):
            errors.append(f'leg 0 seq {seq} kept a unit row, but it is not a pull')

    # 6. Owners: the S guardian is (0,166)'s, the W pair is (0,169)'s, and every other east-room ring guardian is owned by a
    #    row before the plain pull.
    spawns, paths = P.read_spawns(429)
    owner, _per_row = PC.owners_of(units, spawns, paths, roam_yd=15.0)
    if owner.get(20084239) != (0, 166):
        errors.append(f'the S guardian 20084239 is owned by {owner.get(20084239)}, want (0, 166)')
    for guid in (20084221, 20084222):
        if owner.get(guid) != (0, 169):
            errors.append(f'the W pair guardian {guid} is owned by {owner.get(guid)}, want (0, 169)')
    near = [s for s in spawns if s['entry'] in (11480, 11483) and abs(s['x'] - 121.2) < 20 and abs(s['y'] - 429.1) < 20]
    print('    east pylon ring owners:', {s['guid']: owner.get(s['guid']) for s in sorted(near, key=lambda s: s['guid'])})
    late = sorted(s['guid'] for s in near if owner.get(s['guid']) is None or owner[s['guid']] > (0, 169))
    if late:
        errors.append(f'guardian(s) {late} are still alive at the plain pull (0,169)')

    # 7. Ratchets, idempotence and the keys.
    for label, found in (('all legs', dmw_clearance_errors(rows, units)),
                         ('leg 0 of the loaded plan', dmw_protector_errors(rows, units))):
        print(f'    clearance ratchet ({label}): {len(found)} errors')
        if found:
            errors.append(f'the clearance ratchet fails ({label}): {found[:5]}')
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != rows or sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    if twice_r != once_r or sorted(map(str, twice_u)) != sorted(map(str, once_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    for stmt in _split_sql_statements(text):
        if not re.match(r'^(DELETE\s+FROM|UPDATE)\s+', stmt, re.I):
            continue
        where = _split_outside(stmt, r"\s+WHERE\s+")[-1]
        for clause in _where_clauses(where):
            c = clause.strip()
            if DMW_FLOAT_KEY.fullmatch(c):
                errors.append(f'the migration keys a statement on the FLOAT column equality {c!r}')
            elif not re.fullmatch(r"`?(plan|leg|seq|kind)`?\s*(?:=|>=|BETWEEN\s+\d+\s+AND)\s*(?:'[a-z_]+'|\d+)", c):
                errors.append(f'the migration keys a statement on {c!r}, not on plan/leg/seq alone')
    return errors


DMW_NO_HALL_DETOUR_R8 = '2026_12_14_80_tortoisebots_plan_dire_maul_west_no_hall_detour_r8.sql'
DMW_NO_HALL_DETOUR_SKIP = 'no_hall_detour_r8'
# (2,104) and (2,122) are the same point: the gallery's east end. The deleted unit rows' spawn points (x, y).
DMW_NO_HALL_DETOUR_END = (124.8, 539.2, 29.83)
DMW_NO_HALL_DETOUR_UNITS = {20300214: (-103.251, 463.166), 20300215: (-101.388, 570.068), 20300213: (-70.353, 462.695)}
DMW_NO_HALL_DETOUR_RING_PULLS = {20300214: (1, 22), 20300215: (1, 20), 20300213: (1, 25)}   # the leg 1 rows that own them


def test_dire_maul_west_no_hall_detour_r8():
    """The dmw-full1-1051 full run (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, plan done 611/611 in 141 min):
    global step 340 = (2,110), the "pull group 14" detour, took the party down the east stairs and west across the live lower hall
    (z -4.3) to (2,112) at -101.39 570.07, and back up the same way to (2,122), the same point as (2,104). On that walk the Eldreth
    Spirits 11472 killed the mage, the priest, the rogue and the hunter and Magister Kalendris 11487 killed the tank twice, one wipe
    and one back-off pause ("8 member deaths in the last 5 min at leg illyanna_ravenoak, step 341"), one resume; the hall's Spirit
    packs (groups 3, 4, 12) and Kalendris are pulled only in leg 3, so the walk crossed live packs. The detour had no target: group
    14's three unit rows are the lower-hall ring Spectres, which the leg 1 stand pulls (1,15)-(1,27) kill since 2026_12_13_15, and
    the run read the pull as "not-cleared: no member of the step matched a spawn of this map" (step 342). Leg 2 seq 105-121 go and
    the seq gap stays; (2,101) and (2,104) keep their rows with a new comment. Checks the deleted rows, every other row and unit row
    preserved, the counts and count line, that the party stays on the gallery to the stairs at (2,131)/(2,132), the ring owners of
    the deleted spawns, plan_clearance not grown on (2,95,135), and idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_NO_HALL_DETOUR_R8)
    if not os.path.exists(path):
        return [f'{DMW_NO_HALL_DETOUR_R8} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west')
    old, old_units = final_plan('dire_maul_west', skip=DMW_NO_HALL_DETOUR_SKIP)
    errors = []

    # 1. Leg 2 seq 105-121: gone from the plan, 17 rows (16 moves and the pull (2,112)) and its 3 unit rows in the plan without
    #    the file. (2,101) and (2,104) are their old rows but for the comment, and (2,104) is (2,122).
    kept = [q for q in range(105, 122) if (2, q) in rows]
    if kept:
        errors.append(f'leg 2 seq(s) {kept} are still in the plan')
    gone = [q for q in range(105, 122) if (2, q) not in old]
    if gone:
        errors.append(f'leg 2 seq(s) {gone} are missing from the plan without the file')
    gone_pulls = [q for q in range(105, 122) if old.get((2, q), {}).get('kind') == 'pull']
    gone_units = [u for u in old_units if int(u['leg']) == 2 and 105 <= int(u['seq']) <= 121]
    print(f'    leg 2 seq 105-121 without the file: {len([q for q in range(105, 122) if (2, q) in old])} step rows, '
          f'pull(s) {gone_pulls}, {len(gone_units)} unit rows')
    if [q for q in range(105, 122) if (2, q) in old] != list(range(105, 122)):
        errors.append('the plan without the file does not have all of leg 2 seq 105-121')
    if gone_pulls != [112]:
        errors.append(f'the plan without the file has pulls {gone_pulls} in leg 2 seq 105-121, want the one (2,112)')
    if len(gone_units) != 3 or {int(u['seq']) for u in gone_units} != {112}:
        errors.append(f'the plan without the file has {len(gone_units)} unit rows in leg 2 seq 105-121, want the three of (2,112)')
    for seq in (101, 104):
        a = {k: v for k, v in old[(2, seq)].items() if k != 'comment'}
        b = {k: v for k, v in rows[(2, seq)].items() if k != 'comment'}
        if a != b:
            errors.append(f'leg 2 seq {seq} changed a column other than its comment')
        print(f'    (2,{seq}) comment: {rows[(2, seq)]["comment"][:90]}')
    end = tuple(float(rows[(2, 104)][c]) for c in 'xyz')
    if end != tuple(float(rows[(2, 122)][c]) for c in 'xyz') or any(abs(v - w) > 1e-6 for v, w in zip(end, DMW_NO_HALL_DETOUR_END)):
        errors.append(f'(2,104) is at {end} and (2,122) at {tuple(float(rows[(2, 122)][c]) for c in "xyz")}, want the same '
                      f'{DMW_NO_HALL_DETOUR_END}')

    # 2. Every other row and unit row is the plan without the file; the counts and the count line.
    touched = {q for q in set(old) | set(rows) if q[0] == 2 and 101 <= q[1] <= 121}
    for q in sorted(set(old) | set(rows)):
        if q in touched:
            continue
        if old.get(q) != rows.get(q):
            errors.append(f'leg {q[0]} seq {q[1]} changed outside leg 2 seq 101-121')
    if sorted(map(str, (u for u in old_units if not (int(u['leg']) == 2 and 105 <= int(u['seq']) <= 121)))) != \
            sorted(map(str, (u for u in units if not (int(u['leg']) == 2 and 105 <= int(u['seq']) <= 121)))):
        errors.append('a unit row outside leg 2 seq 105-121 changed')
    got = (len({l for l, _q in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        errors.append(f'the count header says {head}, the plan is {got}')
    if got != (6, 594, 112, 297):
        errors.append(f'the plan is {got}, want 6 legs, 594 steps, 112 pull groups, 297 unit rows')

    # 3. The party stays on the gallery from (2,101) to the stairs at (2,131)/(2,132): no move or rest below z 27.
    zs = []
    for q in sorted(q for q in rows if q[0] == 2 and 101 <= q[1] <= 131):
        r = rows[q]
        zs.append((q[1], r['kind'], float(r['z'])))
    print('    leg 2 seq 101-131 z:', ', '.join(f'({s},{k},{z:.3f})' for s, k, z in zs))
    low = [(s, k, z) for s, k, z in zs if k in ('move', 'rest') and z < 0]
    if low:
        errors.append(f'leg 2 row(s) {low} are below the gallery (z 0) between (2,101) and (2,131)')

    # 4. The deleted spawns are the ring Spectres the leg 1 stand pulls (1,15)-(1,27) own.
    leg1 = {(1, q): [(int(u['entry']), float(u['x']), float(u['y'])) for u in units
                     if int(u['leg']) == 1 and int(u['seq']) == q]
            for q in range(15, 28) if (1, q) in rows and rows[(1, q)]['kind'] == 'pull'}
    by_xy = {(round(float(u['x']), 6), round(float(u['y']), 6)): int(u['entry']) for u in gone_units}
    for guid, (x, y) in sorted(DMW_NO_HALL_DETOUR_UNITS.items()):
        entry = by_xy.get((round(x, 6), round(y, 6)))
        hits = sorted(k for k, us in leg1.items()
                      if any(e == entry and abs(ux - x) < 1e-6 and abs(uy - y) < 1e-6 for e, ux, uy in us))
        print(f'    ring spawn {guid} {x} {y} (entry {entry}): leg 1 pull {hits}')
        if entry is None or hits != [DMW_NO_HALL_DETOUR_RING_PULLS[guid]]:
            errors.append(f'ring spawn {guid} at {x} {y} is the unit row of {hits}, want '
                          f'{DMW_NO_HALL_DETOUR_RING_PULLS[guid]}')

    # 5. plan_clearance (the helper's own neutral and 24 yd stand lane) on leg 2 seq 95-135: no error the plan without the file
    #    does not have.
    span = PC.scope_rows((2, 95, 135))
    kw = dict(neutral=DMW_NEUTRAL, stand_lane_yd=24.0)
    old_f, _old_w = PC.clearance(old, old_units, 429, scope=span, **kw)
    new_f, _new_w = PC.clearance(rows, units, 429, scope=span, **kw)
    print(f'    plan_clearance scoped (2,95,135): {len(old_f)} before the file, {len(new_f)} after')
    new_only = [e for e in new_f if e not in old_f]
    for e in new_only:
        print('     new:', e)
        errors.append(f'plan_clearance finds a new error on the plan: {e}')
    for e in old_f:
        if e not in new_f:
            print(f'     gone: {e}')

    # 6. A second run of the file writes the same rows.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != rows or sorted(map(str, once_u)) != sorted(map(str, units)):
        errors.append('the migration does not leave the rows the plan loads')
    if twice_r != once_r or sorted(map(str, twice_u)) != sorted(map(str, once_u)):
        errors.append('the migration is not idempotent (a second run writes other rows)')
    return errors


DMW_GROUP19_OPENING_R10 = '2026_12_14_86_tortoisebots_plan_dire_maul_west_group19_opening_r10.sql'
DMW_GROUP19_OPENING_SKIP = 'group19_opening_r10'
DMW_GROUP19_P = (71.97, 490.646, -3.518)
DMW_GROUP19_O = (70.4, 498.4, -3.518)
DMW_GROUP19_WANDERERS = (20300059, 20300085, 20300086)


def test_dire_maul_west_group19_opening_r10():
    """Dire Maul West leg 0 pull group 19 (global step 111 = (0,111)): the healer died at this pull in four runs (dmw-w1-0152,
    dmw-r1s1-0756, dmw-full1-1051, dmw-r9le-1510). dmw-r9le-1510 ran the r9 rows (stand, rests and pull at P 71.97 490.646): the
    run paused at once, "stand 72.0 490.6 -3.5 has no line of sight to 11476 0x0f (23.4 yd): the tank's first point with a line
    of sight is 14.0 yd off the stand, more than 8.0 yd"; the pack then came onto the members during the pause and the Sorcerer
    killed the healer. The rests stay at P; the stand moves 7.9 yd up the walk to the room opening O 70.40 498.40, where the
    sight line to the Highborne 20300053 is clear (the first sight point is about 6 yd ahead, inside the run's 8 yd rule); the
    pull row is aimed at 20300053's spawn with radius 2.5 so it is the pick and its formation brings the other four. Checks the
    file and counts, that only leg 0 seq 109-112 differ, the rows and their geometry, plan_clearance not grown on (0,100,125),
    and idempotence."""
    import plan_clearance as PC
    path = os.path.join(ROOT, 'sql', 'world', DMW_GROUP19_OPENING_R10)
    if not os.path.exists(path):
        return [f'{DMW_GROUP19_OPENING_R10} is missing']
    text = open(path, encoding='utf-8').read()
    rows, units = final_plan('dire_maul_west')
    old, old_units = final_plan('dire_maul_west', skip=DMW_GROUP19_OPENING_SKIP)
    errors = []

    def xyz(row):
        return (float(row['x']), float(row['y']), float(row['z']))

    def show():
        for label, snap, us in (('without the file', old, old_units), ('with the file', rows, units)):
            for q in range(107, 117):
                r = snap.get((0, q))
                uu = [(int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']))
                      for u in us if int(u['leg']) == 0 and int(u['seq']) == q]
                print(f'    {label} (0,{q}): '
                      f'{(dict((k, r[k]) for k in ("kind", "x", "y", "z", "radius", "param", "flags", "entries")) if r else None)} '
                      f'units {uu}')

    def fail(msg):
        errors.append(msg)
        print('    FAIL:', msg)

    # 1. The file exists; the totals equal its count line.
    got = (len({l for l, _q in rows}), len(rows), sum(1 for r in rows.values() if r['kind'] == 'pull'), len(units))
    head = header_counts(path, 'dire_maul_west')
    print(f'    plan {got[1]} steps, {got[2]} pull groups, {got[3]} unit rows; header {head}')
    if head != got:
        fail(f'the count header says {head}, the plan is {got}')
    if got != (6, 594, 112, 297):
        fail(f'the plan is {got}, want 6 legs, 594 steps, 112 pull groups, 297 unit rows')

    # 2. Only (0,109)-(0,112) differ from the plan without the file; the rows it writes.
    changed = sorted(q for q in set(old) | set(rows) if old.get(q) != rows.get(q))
    print('    changed step keys:', changed)
    if changed != [(0, 109), (0, 110), (0, 111), (0, 112)]:
        fail(f'the file changes {changed}, want only (0,109)-(0,112)')
    key_u = lambda u: (int(u['idx']), int(u['entry']), float(u['x']), float(u['y']), float(u['z']), u['role'], u['comment'])
    pull_units = [u for u in units if int(u['leg']) == 0 and int(u['seq']) == 111]
    old_pull_units = [u for u in old_units if int(u['leg']) == 0 and int(u['seq']) == 111]
    if sorted(map(key_u, pull_units)) != sorted(map(key_u, old_pull_units)):
        fail('the unit rows of (0,111) changed')
    if sorted(map(key_u, [u for u in units if not (int(u['leg']) == 0 and int(u['seq']) == 111)])) != \
            sorted(map(key_u, [u for u in old_units if not (int(u['leg']) == 0 and int(u['seq']) == 111)])):
        fail('a unit row outside (0,111) changed')
    for q in (109, 112):
        r = rows.get((0, q), {})
        if r.get('kind') != 'rest' or int(r.get('flags', -1)) != 1048576 or not all(
                abs(a - b) < 1e-6 for a, b in zip(xyz(r), DMW_GROUP19_P)):
            fail(f'(0,{q}) is {r.get("kind")} at {xyz(r) if r else None} flags {r.get("flags")}, '
                 f'want rest at P {DMW_GROUP19_P} with flags 1048576')
    r = rows.get((0, 110), {})
    if r.get('kind') != 'move' or int(r.get('flags', -1)) != 0 or not all(
            abs(a - b) < 1e-6 for a, b in zip(xyz(r), DMW_GROUP19_O)):
        fail(f'(0,110) is {r.get("kind")} at {xyz(r) if r else None} flags {r.get("flags")}, '
             f'want a plain move at O {DMW_GROUP19_O}')
    pull = rows.get((0, 111), {})
    old_pull = old.get((0, 111), {})
    for col in ('kind', 'entries', 'param', 'flags'):
        if pull.get(col) != old_pull.get(col):
            fail(f'(0,111) {col} = {pull.get(col)!r}, want the plan without the file\'s {old_pull.get(col)!r}')
    spawns, _paths = P.read_spawns(429)
    by_guid = {s['guid']: s for s in spawns}
    sp53 = by_guid.get(20300053)
    u53 = [u for u in pull_units if sp53 is not None and int(u['entry']) == sp53['entry']
           and math.dist(xyz(u), (sp53['x'], sp53['y'], sp53['z'])) <= 0.01]
    if len(u53) != 1:
        fail(f'the unit row of 20300053 is {u53}, want one row at its spawn {sp53}')
    else:
        if not all(abs(a - b) < 1e-6 for a, b in zip(xyz(pull), xyz(u53[0]))):
            fail(f'(0,111) point {xyz(pull)} is not the unit row of 20300053 {xyz(u53[0])}')
    if abs(float(pull.get('radius', -1)) - 2.5) > 1e-6:
        fail(f'(0,111) radius = {pull.get("radius")}, want 2.5')

    # 3. Geometry: P -> O, the pack's distances from O, the radius pick and the wanderers.
    P_pt = xyz(rows[(0, 109)])
    O = xyz(rows[(0, 110)])
    po = math.dist(P_pt, O)
    print(f'    P {P_pt} -> O {O}: {po:.3f} yd')
    if not (7.8 <= po <= 8.0):
        fail(f'P -> O is {po:.3f} yd, want 7.8-8.0')
    d53 = math.dist(O, xyz(u53[0])) if len(u53) == 1 else -1.0
    print(f'    from O to 20300053: {d53:.2f} yd')
    if not (21.0 <= d53 <= 22.5):
        fail(f'20300053 is {d53:.2f} yd from O, want 21.0-22.5')
    for u in pull_units:
        d = math.dist(O, xyz(u))
        print(f'    from O unit {int(u["entry"])} idx {int(u["idx"])} at {xyz(u)}: {d:.2f} yd')
        if not (len(u53) == 1 and u is u53[0]) and d < 24.5:
            fail(f'unit {int(u["entry"])} idx {int(u["idx"])} is {d:.2f} yd from O, want 24.5 or more')
    within = [u for u in pull_units if math.dist(xyz(pull), xyz(u)) <= float(pull['radius'])]
    print(f'    unit rows within (0,111) radius {float(pull["radius"])}: '
          f'{[(int(u["entry"]), int(u["idx"]), round(math.dist(xyz(pull), xyz(u)), 2)) for u in pull_units]}')
    if len(within) != 1 or not (len(u53) == 1 and within[0] is u53[0]):
        fail(f'{len(within)} unit row(s) of (0,111) lie within its radius, want only 20300053')
    for guid in DMW_GROUP19_WANDERERS:
        s = by_guid.get(guid)
        if s is None:
            fail(f'wanderer spawn {guid} is missing from spawns-map429')
            continue
        at_s = (s['x'], s['y'], s['z'])
        d_o, d_p = math.dist(O, at_s), math.dist(P_pt, at_s)
        print(f'    wanderer {guid} at {at_s}: {d_o:.2f} yd from O, {d_p:.2f} yd from P')
        if d_o < 27.0:
            fail(f'wanderer {guid} is {d_o:.2f} yd from O, want 27.0 or more')
        if d_p < 29.0:
            fail(f'wanderer {guid} is {d_p:.2f} yd from P, want 29.0 or more')

    # 4. plan_clearance (as the r8 test builds it) on leg 0 seq 100-125: no error the plan without the file lacks.
    span = PC.scope_rows((0, 100, 125))
    kw = dict(neutral=DMW_NEUTRAL, stand_lane_yd=24.0)
    old_f, _old_w = PC.clearance(old, old_units, 429, scope=span, **kw)
    new_f, _new_w = PC.clearance(rows, units, 429, scope=span, **kw)
    print(f'    plan_clearance scoped (0,100,125): {len(old_f)} before the file, {len(new_f)} after')
    for e in new_f:
        if e not in old_f:
            print('     new:', e)
            fail(f'plan_clearance finds a new error on the plan: {e}')
    for e in old_f:
        if e not in new_f:
            print(f'     gone: {e}')

    # 5. A second run of the file (on the plan without it and on the plan itself) gives the same rows.
    once_r, once_u = apply_migration(old, old_units, text, 'dire_maul_west')
    twice_r, twice_u = apply_migration(once_r, once_u, text, 'dire_maul_west')
    if once_r != rows or sorted(map(str, once_u)) != sorted(map(str, units)):
        fail('the migration does not leave the rows the plan loads')
    if twice_r != once_r or sorted(map(str, twice_u)) != sorted(map(str, once_u)):
        fail('the migration is not idempotent (a second run writes other rows)')
    again_r, again_u = apply_migration(rows, units, text, 'dire_maul_west')
    if again_r != rows or sorted(map(str, again_u)) != sorted(map(str, units)):
        fail('a second run of the file on the plan changes the rows')

    if errors:
        show()
    return errors


KROLDOK_LEG2_UPPER_ROUTE = '2026_12_14_49_tortoisebots_plan_kroldok_stronghold_leg2_upper_route.sql'
KROLDOK_LEG2_APPROACH = (-7300.0, -3982.0, 263.79)


def test_kroldok_leg2_upper_route():
    """kroldok-first1-0227 (2026-12-14, level 45, the plan's first live run): the upper-floor walk to pull group 4.

    Leg 2 seq 5 stood at -7312.3 -3995.0 264.5, 16.8 yd from 258100 of the pack of seq 6 (inside its reach): the run's
    approach hops could not walk the mesh route up (it leaves for the leg 1 floor first) and the run stopped at global step
    33 of 83. The approach is now -7300 -3982 263.79, 29.4 yd from 258100 and 41.8 yd from Nar'gurk, and the walk to it is
    31 move rows at map 3039's mesh route corners (each hop a complete path-check, 1045.9 yd). The route passes the camps
    of pull groups 8 and 10, so those pulls go before the route row nearest their camp. Every other row is the 61 file's."""
    path = os.path.join(ROOT, 'sql', 'world', KROLDOK_LEG2_UPPER_ROUTE)
    if not os.path.exists(path):
        return [f'{KROLDOK_LEG2_UPPER_ROUTE} is missing']
    errors = []
    final_steps, final_units = final_plan('kroldok_stronghold')
    base_steps, base_units = final_plan('kroldok_stronghold', skip='leg2_upper_route')

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    pulls = {}
    for k, s in final_steps.items():
        if s['kind'] != 'pull':
            continue
        m = re.match(r'pull group (\d+)(;|$)', str(s['comment']))
        if m:
            pulls[(k[0], int(m.group(1)))] = s
    g4 = pulls.get((2, 4))
    if g4 is None:
        return ['kroldok_stronghold: leg 2 pull group 4 is gone']
    g4_key = (2, g4['seq'])

    # 1. The approach: P, 28-32 yd from its own pack, 32+ yd from every later row on its storey.
    approach = final_steps.get((2, g4['seq'] - 1))
    if approach is None or approach['kind'] != 'move':
        errors.append('kroldok_stronghold: leg 2 pull group 4 has no approach move right before it')
    else:
        at = pos(approach)
        if math.dist(at, KROLDOK_LEG2_APPROACH) > 0.01:
            errors.append(f'kroldok_stronghold: the pull group 4 approach is not the mesh floor point '
                          f'{KROLDOK_LEG2_APPROACH[0]:.0f} {KROLDOK_LEG2_APPROACH[1]:.0f} {KROLDOK_LEG2_APPROACH[2]:.2f}')
        own = [pos(u) for u in final_units if (int(u['leg']), int(u['seq'])) == g4_key]
        if not own:
            errors.append('kroldok_stronghold: leg 2 pull group 4 has no pack unit rows')
        else:
            near = min(math.dist(at, q) for q in own)
            if not 28.0 <= near <= 32.0:
                errors.append(f'kroldok_stronghold: the pull group 4 approach stands {near:.1f} yd from 258100 '
                              f'(28-32 yd: outside its reach + 8 yd, inside the 30 yd shot)')
        later = [pos(u) for u in final_units if (int(u['leg']), int(u['seq'])) > g4_key]
        later += [pos(s) for k, s in final_steps.items() if k > g4_key and s['kind'] == 'boss']
        close = [q for q in later if abs(at[2] - q[2]) <= 12.0 and math.dist(at, q) < 32.0]
        if close:
            errors.append(f'kroldok_stronghold: the pull group 4 approach stands {min(math.dist(at, q) for q in close):.1f} '
                          f'yd from a later row on its storey (min 32)')

    # 2. The route rows: in order between pull group 3 and P, hops <= 40 yd, rows 25+ yd from every later pack on their storey.
    route = [(k, s) for k, s in sorted(final_steps.items())
             if k[0] == 2 and 5 <= k[1] < g4['seq'] and s['kind'] == 'move']
    if len(route) < 2:
        errors.append('kroldok_stronghold: the leg 2 upper route move rows are gone')
    moves = [(k, pos(s)) for k, s in route]
    for (ka, a), (kb, b) in zip(moves, moves[1:]):
        if math.dist(a, b) > 40.0:
            errors.append(f'kroldok_stronghold: the leg 2 upper route hops {math.dist(a, b):.1f} yd from {ka} to {kb} '
                          f'(max 40)')
    for k, s in route:
        if s['kind'] != 'move':
            continue
        at = pos(s)
        near = min((math.dist(at, pos(u)) for u in final_units
                    if (int(u['leg']), int(u['seq'])) > k and abs(float(u['z']) - at[2]) <= 12.0), default=None)
        if near is not None and near < 25.0:
            errors.append(f'kroldok_stronghold: leg 2 upper route row {k} stands {near:.1f} yd from a pack not cleared '
                          f'yet (min 25)')

    # 3. Every other row is the 61 file's row (its seq only moves).
    def free(k):
        return not (k[0] == 2 and k[1] >= 5)

    for k, s in base_steps.items():
        if free(k) and final_steps.get(k) != s:
            errors.append(f'kroldok_stronghold: step {k} is not the 61 file\'s row')
    if [dict(u) for u in base_units if free((int(u['leg']), int(u['seq'])))] != \
            [dict(u) for u in final_units if free((int(u['leg']), int(u['seq'])))]:
        errors.append('kroldok_stronghold: a unit row outside leg 2 seq 5+ changed')

    def ident(r, drop=('seq', 'plan')):
        return tuple((c, str(v)) for c, v in sorted(r.items()) if c not in drop)

    moved = {(2, 10), (2, 12)}
    available = [(k, s) for k, s in final_steps.items() if k[0] == 2 and k[1] >= 5]
    taken = set()
    for k, s in base_steps.items():
        if k[0] != 2 or k[1] < 6:
            continue
        drop = ('seq', 'plan', 'comment') if k in moved else ('seq', 'plan')
        same = [(kk, ss) for kk, ss in available if kk not in taken and ident(ss, drop) == ident(s, drop)]
        if len(same) != 1:
            errors.append(f'kroldok_stronghold: the 61 file\'s leg 2 row {k} is not carried over once')
        else:
            taken.add(same[0][0])
    if any(s['kind'] == 'move' and math.dist(pos(s), (-7312.287, -3995.009, 264.499)) <= 0.01
           for s in final_steps.values()):
        errors.append('kroldok_stronghold: the old pull group 4 approach -7312.3 -3995.0 is still a row')

    # 4. The changed rows add no clearance error over the plan before the migration.
    last = max(k[1] for k in final_steps if k[0] == 2)
    new_errors = PC.clearance_errors(final_steps, final_units, EXPECTED_MAPS['kroldok_stronghold'],
                                     scope=PC.scope_rows((2, 5, last)))
    errors.extend(f'kroldok_stronghold: clearance: {e}' for e in new_errors)

    # 5. The header states the counts of the plan before the leg 4 upper route (later migrations change the totals), and
    # applied to the plan before the migration it gives the plan after it.
    settled_steps, settled_units = final_plan('kroldok_stronghold', skip='leg4_upper_route')
    want = (len({k[0] for k in settled_steps}), len(settled_steps),
            sum(1 for s in settled_steps.values() if s['kind'] == 'pull'), len(settled_units))
    counts = header_counts(path, 'kroldok_stronghold')
    if counts != want:
        errors.append(f"the header counts {counts} are not the plan's {want} before the leg 4 upper route")
    if counts != (6, 115, 63, 146):
        errors.append(f'the plan before the leg 4 upper route is {counts}, not (6, 115, 63, 146)')
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(base_steps, list(base_units), text, 'kroldok_stronghold')
    again, again_units = apply_migration(rows, list(units), text, 'kroldok_stronghold')
    if again != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps or sorted(map(str, units)) != sorted(map(str, final_units)):
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


KROLDOK_LEG4_UPPER_ROUTE = '2026_12_14_60_tortoisebots_plan_kroldok_stronghold_leg4_upper_route.sql'
KROLDOK_LEG4_APPROACH = (-7140.78, -4462.35, 243.75)


def test_kroldok_leg4_upper_route():
    """kroldok-r2a-0625 (2026-12-14, level 45, steps 28-end): the walked route up to Bossman Toof's floor.

    Leg 4 seq 0 was the move 'to' at -7171.6 -4451.2 244.6, the plan's own first point and exactly on 257888 of the pack
    of seq 1, so the run held it, refused the teleport and after one resume refused to walk into the pack: it stopped at
    global step 92 of 114. The approach is now -7140.8 -4462.4 243.75, 28.3 yd from the pack's nearest unit (outside its
    reach + 8 yd) and 33.1 yd from Bossman Toof's row, and the walk to it from leg 3's boss is 19 move rows at map
    3039's mesh route corners (584.4 yd; every hop a complete path-check, each row 25+ yd from every pack not cleared
    yet). The route passes the camps of leg 4 pull group 9 and leg 5 pull group 0: those pulls go right before the route
    row nearest their camp with their own stand, radius, entries and unit rows, and leg 5's rows after its 'to' point are
    written again shifted by -1. Every other row is the plan's before this migration."""
    path = os.path.join(ROOT, 'sql', 'world', KROLDOK_LEG4_UPPER_ROUTE)
    if not os.path.exists(path):
        return [f'{KROLDOK_LEG4_UPPER_ROUTE} is missing']
    errors = []
    final_steps, final_units = final_plan('kroldok_stronghold')
    base_steps, base_units = final_plan('kroldok_stronghold', skip='leg4_upper_route')

    def pos(r):
        return (float(r['x']), float(r['y']), float(r['z']))

    pulls = {}
    for k, s in final_steps.items():
        if s['kind'] != 'pull':
            continue
        m = re.match(r'pull group (\d+)(;|$)', str(s['comment']))
        if m:
            pulls[(k[0], int(m.group(1)))] = s
    g0 = pulls.get((4, 0))
    if g0 is None:
        return ['kroldok_stronghold: leg 4 pull group 0 is gone']
    g0_key = (4, g0['seq'])

    # 1. P4: the leg 4 'to' point right before pull group 0, 28-32 yd from its own pack and clear of every later row.
    approach = final_steps.get((4, g0['seq'] - 1))
    if approach is None or approach['kind'] != 'move':
        errors.append('kroldok_stronghold: leg 4 pull group 0 has no approach move right before it')
    else:
        at = pos(approach)
        if math.dist(at, KROLDOK_LEG4_APPROACH) > 0.01:
            errors.append(f'kroldok_stronghold: the leg 4 pull group 0 approach is not the mesh floor point '
                          f'{KROLDOK_LEG4_APPROACH[0]:.0f} {KROLDOK_LEG4_APPROACH[1]:.0f} {KROLDOK_LEG4_APPROACH[2]:.2f}')
        own = [pos(u) for u in final_units if (int(u['leg']), int(u['seq'])) == g0_key]
        if not own:
            errors.append('kroldok_stronghold: leg 4 pull group 0 has no pack unit rows')
        else:
            near = min(math.dist(at, q) for q in own)
            if not 28.0 <= near <= 32.0:
                errors.append(f'kroldok_stronghold: the leg 4 pull group 0 approach stands {near:.1f} yd from its '
                              f'nearest unit (28-32 yd: outside its reach + 8 yd, inside the tank\'s shot)')
        boss = next((pos(s) for k, s in final_steps.items() if k[0] == 4 and s['kind'] == 'boss'), None)
        if boss is None:
            errors.append('kroldok_stronghold: leg 4 has no boss row')
        elif math.dist(at, boss) < 28.0:
            errors.append(f'kroldok_stronghold: the leg 4 pull group 0 approach stands {math.dist(at, boss):.1f} yd '
                          f'from Bossman Toof\'s row (min 28)')
        later = [pos(u) for u in final_units if (int(u['leg']), int(u['seq'])) > g0_key]
        later += [pos(s) for k, s in final_steps.items() if k > g0_key and s['kind'] == 'boss']
        close = [q for q in later if abs(at[2] - q[2]) <= 12.0 and math.dist(at, q) < 32.0]
        if close:
            errors.append(f'kroldok_stronghold: the leg 4 pull group 0 approach stands {min(math.dist(at, q) for q in close):.1f} '
                          f'yd from a later row on its storey (min 32)')

    # 2. The route rows: in order after leg 3's boss and before P4, hops <= 40 yd, each 25+ yd from every later pack.
    if approach is not None:
        prev = final_steps[max(k for k in final_steps if k[0] == 3)]
        route = [(k, s) for k, s in sorted(final_steps.items()) if k[0] == 4 and k[1] < approach['seq']]
        route = [(k, s) for k, s in route if s['kind'] == 'move']
        if len(route) < 2:
            errors.append('kroldok_stronghold: the leg 4 upper route move rows are gone')
        for k, s in route:
            hop = math.dist(pos(prev), pos(s))
            if hop > 40.0:
                errors.append(f'kroldok_stronghold: the leg 4 upper route hops {hop:.1f} yd into {k} (max 40)')
            prev = s
        for k, s in route:
            at = pos(s)
            near = min((math.dist(at, pos(u)) for u in final_units if (int(u['leg']), int(u['seq'])) > k
                        and abs(float(u['z']) - at[2]) <= 12.0), default=None)
            near_boss = min((math.dist(at, pos(b)) for kk, b in final_steps.items() if kk > k and b['kind'] == 'boss'
                             and abs(float(b['z']) - at[2]) <= 12.0), default=None)
            found = [d for d in (near, near_boss) if d is not None]
            if found and min(found) < 25.0:
                errors.append(f'kroldok_stronghold: leg 4 upper route row {k} stands {min(found):.1f} yd from a pack '
                              f'not cleared yet (min 25)')

    # 3. Every other row is the plan's before the migration: legs 0-3 and leg 5's 'to' unchanged, leg 5 after it
    # shifted by -1, the two pulled packs moved with their own row, and leg 4's other rows carried over once.
    for k, s in base_steps.items():
        if k[0] < 4 or k == (5, 0):
            if final_steps.get(k) != s:
                errors.append(f'kroldok_stronghold: step {k} is not the plan\'s row')
    for seq in range(2, 7):
        if final_steps.get((5, seq - 1)) != dict(base_steps[(5, seq)], seq=seq - 1):
            errors.append(f'kroldok_stronghold: leg 5 row {seq} is not carried over at {seq - 1}')

    def ident(r, drop=('seq', 'plan')):
        return tuple((c, str(v)) for c, v in sorted(r.items()) if c not in drop)

    for (leg, seq), comment in (((4, 14), 'cleared on the way up: leg 4 pull group 9'),
                                ((5, 1), 'cleared on the way up: leg 5 pull group 0')):
        src = base_steps[(leg, seq)]
        same = [k for k, s in final_steps.items() if s['comment'] == comment
                and ident(s, ('seq', 'plan', 'leg', 'comment')) == ident(src, ('seq', 'plan', 'leg', 'comment'))]
        if len(same) != 1:
            errors.append(f'kroldok_stronghold: the plan\'s pull row {leg}/{seq} is not moved once with its stand, '
                          f'radius and entries')
    if any(s['kind'] == 'move' and math.dist(pos(s), (-7171.59, -4451.16, 244.64)) <= 0.01
           for s in final_steps.values()):
        errors.append('kroldok_stronghold: the old leg 4 to point -7171.6 -4451.2 is still a row')
    for k, s in base_steps.items():
        if k[0] != 4 or k[1] in (0, 14):
            continue
        same = [kk for kk, ss in final_steps.items() if ident(ss) == ident(s)]
        if len(same) != 1:
            errors.append(f'kroldok_stronghold: the plan\'s leg 4 row {k} is not carried over once')
    if sorted(map(str, [u for u in base_units if int(u['leg']) < 4])) != \
            sorted(map(str, [u for u in final_units if int(u['leg']) < 4])):
        errors.append('kroldok_stronghold: a unit row outside leg 4 changed')

    def unit_ident(u):
        return tuple((c, str(v)) for c, v in sorted(u.items()) if c not in ('plan', 'leg', 'seq', 'idx'))

    if sorted(unit_ident(u) for u in base_units if int(u['leg']) in (4, 5)) != \
            sorted(unit_ident(u) for u in final_units if int(u['leg']) in (4, 5)):
        errors.append('kroldok_stronghold: a leg 4/5 unit row changed beyond its leg and seq')

    # 4. The changed rows add no clearance error over the plan before the migration.
    new_errors = PC.clearance_errors(final_steps, final_units, EXPECTED_MAPS['kroldok_stronghold'],
                                     scope=PC.scope_rows(4, 5))
    old_errors = PC.clearance_errors(base_steps, base_units, EXPECTED_MAPS['kroldok_stronghold'],
                                     scope=PC.scope_rows(4, 5))
    errors.extend(f'kroldok_stronghold: clearance: {e}' for e in new_errors if e not in old_errors)

    # 5. Bossman Toof's boss row stays the leg's last row, and the header states the final plan's counts.
    last = max(k[1] for k in final_steps if k[0] == 4)
    if final_steps[(4, last)]['kind'] != 'boss':
        errors.append(f'kroldok_stronghold: leg 4 seq {last} is not the boss row')
    want = (len({k[0] for k in final_steps}), len(final_steps),
            sum(1 for s in final_steps.values() if s['kind'] == 'pull'), len(final_units))
    counts = header_counts(path, 'kroldok_stronghold')
    if counts != want:
        errors.append(f"the header counts {counts} are not the final plan's {want}")
    if counts != (6, 134, 63, 146):
        errors.append(f'the final plan is {counts}, not (6, 134, 63, 146)')
    text = open(path, encoding='utf-8').read()
    rows, units = apply_migration(base_steps, list(base_units), text, 'kroldok_stronghold')
    again, again_units = apply_migration(rows, list(units), text, 'kroldok_stronghold')
    if again != rows or sorted(map(str, again_units)) != sorted(map(str, units)):
        errors.append('the migration is not idempotent: a second run writes other rows')
    if rows != final_steps or sorted(map(str, units)) != sorted(map(str, final_units)):
        errors.append('applied to the plan before it, the migration does not give the final plan')
    return errors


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
    problems = test_maraudon_purple_group55_sight_stand()
    print('maraudon purple group 55 sight stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_maraudon_purple_crossroads_packs()
    print('maraudon purple crossroads packs:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_live_groups()
    print('dire_maul_east live groups:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_lasher_ironbark()
    print('dire_maul_east lasher ironbark:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_stand_46_29()
    print('dire_maul_east stand 46 29:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_whips_first_ironbark_floor()
    print('dire_maul_east whips first ironbark floor:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_whip_stands_stalker_stand()
    print('dire_maul_east whip stands stalker stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_group47_stand_group26_in_shot()
    print('dire_maul_east group 47 stand, group 26 in shot:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_group28_stand_off_satyrs()
    print('dire_maul_east group 28 stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_stalker_ambush_off_group26()
    print('dire_maul_east stalker ambush:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_east_group46_stand_lasher_reach()
    print('dire_maul_east group 46 stand, lasher reach:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_protectors()
    print('dire_maul_west protectors:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_eldreth_stands()
    print('dire_maul_west eldreth stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_leg1_walk()
    print('dire_maul_west leg1 walk:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_group21_first()
    print('dire_maul_west group21 first:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_full_rests()
    print('dire maul west full rests:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_group3_east_stand()
    print('dire maul west group3 east stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_pylon1_stands()
    print('dire maul west pylon1 stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_protector_two_laps()
    print('dire maul west protector two laps:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_upper_room_stands()
    print('dire maul west upper room stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_stand_lanes()
    print('dire maul west stand lanes:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_spectre_camp()
    print('dire maul west spectre camp:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_group29_rest_stand()
    print('dire maul west group29 rest stand:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_spectre_lane_points()
    print('dire maul west spectre lane points:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_float_safe_relanding()
    print('dire maul west float safe relanding:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_sweep_stands()
    print('dire maul west sweep stands:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_r2_routes()
    print('dire maul west r2 routes:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_hall_ring_sweep()
    print('dire maul west hall ring sweep:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_pack_before_illyanna()
    print('dire maul west pack before Illyanna:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_east_gallery_walk()
    print('dire maul west east gallery walk:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_gallery_order()
    print('dire maul west gallery order:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_pylon_last_pulls()
    print('dire maul west pylon last pulls:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_no_hall_detour_r8()
    print('dire maul west no hall detour r8:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_dire_maul_west_group19_opening_r10()
    print('dire maul west group19 opening r10:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_kroldok_leg2_upper_route()
    print('kroldok_stronghold leg 2 upper route:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    problems = test_kroldok_leg4_upper_route()
    print('kroldok_stronghold leg 4 upper route:', 'PASS' if not problems else 'FAIL')
    for problem in problems:
        print('   ', problem)
    bad += bool(problems)
    print('PASS' if not bad else f'FAIL ({bad} plans/checks)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
