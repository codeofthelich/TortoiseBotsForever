#!/usr/bin/env python3
"""Re-anchor an exported dungeon plan to THIS world's spawns (TBF #159).

The agent's plan files (forever-agent `dungeons/<plan>.json`) were written on Turtle WoW. `plan-export --forever` turns
them into rows for this module, but the unit rows keep the Turtle positions, and `.tb plan check` matches unit rows to
the pinned world DB's creature spawns (forever/src/host/run/TbPlanMatch.h: 5 yd matched, 15 yd near, one-to-one).
This script reads the exporter's SQL and the map's spawn list (forever/data/plans/spawns-map<N>.tsv, written from the
pinned TDB) and writes the same plan with every unit row on a spawn of this world:

  1. pack, boss and first rows: each takes the nearest free spawn of its entry within 15 yd (the check's own rule,
     nearest pairs first, route order breaks ties);
  2. patrol rows: a patrol row that repeats an earlier step's patrol (same entry, same point) is dropped: the creature is
     killed at the first step that names it, and two rows cannot both match one spawn. The others take the free
     patroller of their entry whose spawn point or waypoint path passes nearest to the row (within 25 yd); a patrol row
     the module itself pairs with a pack row of its own step (TbPlanMatch pass 3) is left as it is;
  3. a pack row still without a spawn takes the nearest free spawn of its entry within 30 yd (logged with the distance);
  4. a row whose entry has NO spawn on this map (a Turtle-only creature) is dropped, and the entry leaves the step's
     `entries`; any other row still without a spawn is dropped and logged;
  5. a pull step left with no unit row is dropped (the pack is not in this world) and the leg's steps are renumbered.

Every kept row is written at its spawn's exact position, so the live check reads it as `matched`. Per-plan fixes (doors,
moved boss points) are applied after that from PLAN_FIXES below; each one says why. The report goes to stderr.

`--from-steps` writes a plan from a Turtle-route export, which carries no unit rows (TBF #546): every pull's pack
members are made from this world's spawns (nearest pairs first across the plan; a patroller through its own waypoint
path), a pull whose pack stands farther than the route's point is re-centred on it, a pull a script summons (no spawn at
all) keeps no unit rows, and a Turtle-only boss, entry or whole leg goes (EVENT_BOSSES, TURTLE_ONLY, DROP_LEGS name
each). The object steps are moved to this world's object spawn; a script-made object stays where the route put it.

usage: python3 forever/tools/plan_rows_forever.py --sql <exported plan_<plan>.sql> --out <file.sql> [--report <file.md>]
       python3 forever/tools/plan_rows_forever.py --from-steps --plan <name> --sql <data/sql/world/migration.sql> \
           --source <the plan row's source> --out <file.sql> [--boss-names <tsv>]
"""
import argparse
import math
import os
import re
import sys
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, 'data', 'plans')

MATCH_YD = 5.0
NEAR_YD = 15.0
PATROL_YD = 25.0
REANCHOR_YD = 30.0

# ------------------------------------------------------------------------------------------------------------- parsing

def split_vals(s):
    vals, i, n = [], 0, len(s)
    while i < n:
        while i < n and s[i] in ' ,':
            i += 1
        if i >= n:
            break
        if s[i] == "'":
            i += 1
            b = []
            while True:
                if s[i] == "'" and i + 1 < n and s[i + 1] == "'":
                    b.append("'")
                    i += 2
                elif s[i] == "'":
                    i += 1
                    break
                else:
                    b.append(s[i])
                    i += 1
            vals.append(b and ''.join(b) or '')
        else:
            j = i
            while j < n and s[j] != ',':
                j += 1
            t = s[i:j].strip()
            i = j
            vals.append(float(t) if '.' in t else int(t))
    return vals


def parse_sql(text):
    """{table: (columns, [row dict])} for every INSERT of the exporter's format (one row a line)."""
    out = {}
    for m in re.finditer(r"INSERT INTO `(\w+)` \(([^)]*)\) VALUES\n(.*?)(?:;\n|\nON DUPLICATE)", text, re.S):
        t = m.group(1)
        cols = [c.strip(' `') for c in m.group(2).split(',')]
        rows = out.setdefault(t, (cols, []))[1]
        for line in m.group(3).split('\n'):
            line = line.strip().rstrip(',')
            if line.startswith('('):
                rows.append(dict(zip(cols, split_vals(line[1:-1]))))
    return out


def read_spawns(mp):
    spawns, paths = [], defaultdict(list)
    with open(os.path.join(DATA, f'spawns-map{mp}.tsv')) as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            g, e, x, y, z, mt, kind, path, *extra = line.rstrip('\n').split('\t')
            if kind == 'creature':
                # an optional 9th column is the spawn's wander_distance in yd (the committed lists do not carry it yet: 0)
                spawns.append(dict(guid=int(g), entry=int(e), x=float(x), y=float(y), z=float(z), move=int(mt), path=int(path),
                                   wander=float(extra[0]) if extra and extra[0] else 0.0))
    pf = os.path.join(DATA, f'paths-map{mp}.tsv')
    if os.path.exists(pf):
        with open(pf) as f:
            for line in f:
                if line.startswith('#') or not line.strip():
                    continue
                p, n, x, y, z = line.split('\t')
                paths[int(p)].append((float(x), float(y), float(z)))
    return spawns, paths


def d3(a, b):
    return math.dist((a['x'], a['y'], a['z']), (b['x'], b['y'], b['z']))

# ------------------------------------------------------------------------------------------------------------- re-anchor

def reanchor(plan, steps, units, spawns, paths, log):
    by_entry = defaultdict(list)
    for s in spawns:
        by_entry[s['entry']].append(s)
    order = sorted(range(len(units)), key=lambda i: (units[i]['leg'], units[i]['seq'], units[i]['idx']))
    got = {}            # unit index -> spawn
    used = set()
    drop = {}           # unit index -> why

    def greedy(rows, limit, cand, how):
        pairs = []
        for i in rows:
            for s in cand(units[i]):
                d = how(units[i], s)
                if d <= limit:
                    pairs.append((round(d, 4), order.index(i), s['guid'], i, s))
        pairs.sort(key=lambda p: p[:3])
        for d, _, g, i, s in pairs:
            if i in got or i in drop or g in used:
                continue
            got[i] = s
            used.add(g)

    # 4 first: entries with no spawn at all on this map
    for i in order:
        if not by_entry.get(units[i]['entry']):
            drop[i] = f"entry {units[i]['entry']} has no spawn on map {plan['map']} (not in this world)"
    # 2a: repeated patrols
    seen = {}
    for i in order:
        u = units[i]
        if u['role'] != 'patrol' or i in drop:
            continue
        key = (u['entry'], round(u['x'], 1), round(u['y'], 1), round(u['z'], 1))
        if key in seen and seen[key] != (u['leg'], u['seq']):
            drop[i] = f"the same patrol as leg {seen[key][0]} seq {seen[key][1]} (killed there)"
        else:
            seen.setdefault(key, (u['leg'], u['seq']))
    # 1: pack, boss, first
    greedy([i for i in order if units[i]['role'] != 'patrol' and i not in drop], NEAR_YD,
           lambda u: by_entry[u['entry']], d3)

    # 2b: patrol rows against patrollers' spawn points and paths
    def path_dist(u, s):
        best = d3(u, s)
        for (x, y, z) in paths.get(s['path'], []):
            best = min(best, math.dist((u['x'], u['y'], u['z']), (x, y, z)))
        return best
    greedy([i for i in order if units[i]['role'] == 'patrol' and i not in drop], PATROL_YD,
           lambda u: [s for s in by_entry[u['entry']] if s['move'] == 2 or s['path']], path_dist)
    greedy([i for i in order if units[i]['role'] == 'patrol' and i not in drop], NEAR_YD,
           lambda u: by_entry[u['entry']], d3)
    # 2c: a patrol the module pairs with its own step's pack row (TbPlanMatch pass 3)
    shared = set()
    for i in order:
        u = units[i]
        if u['role'] != 'patrol' or i in got or i in drop:
            continue
        for j in order:
            v = units[j]
            if j != i and j in got and (v['leg'], v['seq'], v['entry']) == (u['leg'], u['seq'], u['entry']) and v['role'] != 'patrol' \
                    and d3(u, got[j]) <= NEAR_YD:
                shared.add(i)
                break
    # 3: pack rows still without a spawn, wider
    greedy([i for i in order if units[i]['role'] != 'patrol' and i not in got and i not in drop], REANCHOR_YD,
           lambda u: by_entry[u['entry']], d3)
    for i in order:
        if i in got and d3(units[i], got[i]) > NEAR_YD:
            log.append(f"  re-anchored leg {units[i]['leg']} seq {units[i]['seq']} {units[i]['role']} {units[i]['entry']}: "
                       f"{d3(units[i], got[i]):.1f} yd to spawn {got[i]['guid']}")
    for i in order:
        if i not in got and i not in drop and i not in shared:
            near = min((d3(units[i], s) for s in by_entry[units[i]['entry']] if s['guid'] not in used), default=None)
            drop[i] = (f"no free spawn of {units[i]['entry']} within {REANCHOR_YD if units[i]['role'] != 'patrol' else PATROL_YD:.0f} yd"
                       + (f" (nearest free {near:.1f} yd)" if near is not None else " (every spawn is taken)"))

    kept = []
    for i in order:
        u = dict(units[i])
        if i in drop:
            log.append(f"  dropped unit leg {u['leg']} seq {u['seq']} idx {u['idx']} {u['role']} {u['entry']}: {drop[i]}")
            continue
        if i in got:
            s = got[i]
            u['x'], u['y'], u['z'] = s['x'], s['y'], s['z']
            u['_spawn'] = s['guid']
        kept.append(u)
    absent = {units[i]['entry'] for i in drop if drop[i].startswith('entry ')}
    return kept, absent, used

# ------------------------------------------------------------------------------------------------------------- per-plan fixes

def step_at(steps, leg, seq):
    for s in steps:
        if s['leg'] == leg and s['seq'] == seq:
            return s
    raise KeyError((leg, seq))


def insert_step(steps, units, leg, seq, row):
    """Insert a step before (leg, seq); later steps of the leg and their unit rows move up by one."""
    for s in steps:
        if s['leg'] == leg and s['seq'] >= seq:
            s['seq'] += 1
    for u in units:
        if u['leg'] == leg and u['seq'] >= seq:
            u['seq'] += 1
    r = {c: 0 for c in steps[0]}
    r.update(dict(plan=steps[0]['plan'], leg=leg, seq=seq, entries='', comment=''), **row)
    steps.append(r)
    steps.sort(key=lambda s: (s['leg'], s['seq']))


def renumber_leg(steps, units, leg):
    """Steps of the leg 0.. again in their order; the unit rows follow their step."""
    ls = sorted([s for s in steps if s['leg'] == leg], key=lambda s: s['seq'])
    remap = {s['seq']: n for n, s in enumerate(ls)}
    for s in ls:
        s['seq'] = remap[s['seq']]
    for u in units:
        if u['leg'] == leg:
            u['seq'] = remap[u['seq']]


def fix_deadmines(steps, units, log):
    """The in-game checks of this world's Deadmines (client 70959, a real player's spot checks, see
    forever/data/waterys/deadmines-doors.csv): no lever opens a door here; the doors open on a click,
    the Iron Clad Door is blown open by the Defias Cannon (16398, needs the Defias Gunpowder 5397)."""
    # The Mast Room Door (16400) after Sneed and the Foundry Door (16399) after Gilnid: the core links them to the boss's
    # death, and a player clicks them open in this world. A click on an open door does nothing, so an `open` before the
    # wait covers both: a door the death already opened, and one it did not.
    for door, (x, y, z), what in ((16400, (-290.294, -536.960, 49.435), "Mast Room Door, after Sneed"),
                                  (16399, (-168.514, -579.861, 19.316), "Foundry Door, after Gilnid")):
        w = next(s for s in steps if s['kind'] == 'wait_object' and s['entry'] == door)
        insert_step(steps, units, w['leg'], w['seq'], dict(kind='open', entry=door, x=x, y=y, z=z,
                    comment=f'open: the {what}: a player click opens it in this world (client check)'))
        log.append(f"  fix: open {door} ({what}) before its wait (doors open on click in this world)")


def fix_shadowfang_keep(steps, units, log):
    """The courtyard door gossip. The exporter refuses the plan's gossip step (the forever format has no gossip field), so
    the export is made from the plan with that step taken out (forever/docs/PLANS-159-NOTES.md) and the row is put back
    here, in the module's own gossip row form (the Wailing Caverns plan's Disciple row: entry = the NPC, param = the menu
    line, 1-based). The plan is the Horde one (Deathstalker Adamant 3849, faction 68): this world's test party is
    Alliance, so the row names the Alliance prisoner, Sorcerer Ashcrombe 3850 (faction 12, spawn 20016262), menu 301
    line 1. Both have the same SmartAI: the gossip starts his walk to the door (smart_scripts 950000305 / 950000306)."""
    # Leg 0 pull group 2: one Tormented Officer (3873) on the wall above the entrance (z 97). On this world's navmesh the way
    # up is the whole keep: the exporter's approach hops walk through the courtyard (its door shut until Ashcrombe's gossip,
    # leg 4), round the keep and back, ~95 move rows. Live run 1 (2026-11-23) fought the courtyard packs on that walk
    # (4 deaths) and paused at step 18 (off the mesh in the courtyard). The pull and its walk there and back go; the officer
    # stands next to the keep route the later legs walk.
    p2 = next((s for s in steps if s['leg'] == 0 and s['kind'] == 'pull' and s['comment'] == 'pull group 2'), None)
    if p2:
        pulls = sorted((s for s in steps if s['leg'] == 0 and s['kind'] in ('pull', 'boss')), key=lambda s: s['seq'])
        i = pulls.index(p2)
        lo, hi = pulls[i - 1]['seq'], pulls[i + 1]['seq']
        gone = [s for s in steps if s['leg'] == 0 and lo < s['seq'] < hi]
        assert all(s is p2 or (s['kind'] == 'move' and s['comment'] == 'approach path') for s in gone), 'leg 0 between pulls 1 and 3'
        for s in gone:
            steps.remove(s)
        units[:] = [u for u in units if not (u['leg'] == 0 and u['seq'] == p2['seq'])]
        renumber_leg(steps, units, 0)
        log.append(f"  fix: leg 0 pull group 2 (3873 on the wall, z 97) and its {len(gone) - 1} approach moves through the keep dropped")
    # Leg 4 walks from Springvale back to the cells; its last path points drop off the entrance gallery (z 87 -> 83 -> 81 -> 77)
    # and climb back to the cells (z 81): Turtle's navmesh, not this world's. Live run 2 paused there ("no navmesh route
    # reaches" -233.3 2133.3 83.4). The run walks every move on the navmesh, so the points between the gallery and the
    # leg's stand go and the lead bot finds its own way down.
    to4 = next(s for s in steps if s['leg'] == 4 and s['kind'] == 'move' and s['comment'] == 'to')
    gal = next(s for s in steps if s['leg'] == 4 and s['kind'] == 'move' and abs(s['x'] + 234.667) < 0.01
               and abs(s['y'] - 2133.333) < 0.01 and s['z'] > 86.9)
    drop4 = [s for s in steps if s['leg'] == 4 and gal['seq'] < s['seq'] < to4['seq']]
    assert drop4 and all(s['kind'] == 'move' for s in drop4)
    for s in drop4:
        steps.remove(s)
    renumber_leg(steps, units, 4)
    log.append(f"  fix: leg 4: {len(drop4)} path points off the entrance gallery (Turtle's navmesh) dropped before the cells")
    w = next(s for s in steps if s['kind'] == 'wait_object' and s['entry'] == 18895)
    # One row per team, each at its NPC and naming the same door: the party's own row talks, the other one is skipped
    # before any order (StepForTeam), so a Horde run does not wait on the Alliance prisoner.
    door_seq = w['seq']
    insert_step(steps, units, w['leg'], door_seq, dict(kind='gossip', entry=3850, x=-240.904, y=2122.550, z=81.263, param=1,
                flags=2, timeout_s=60, door=18895,
                comment='talk to 3850 Sorcerer Ashcrombe, menu 301 line 1 (Alliance party): he walks to the Courtyard Door'))
    insert_step(steps, units, w['leg'], door_seq + 1, dict(kind='gossip', entry=3849, x=-243.712, y=2113.720, z=81.263,
                param=1, flags=4, timeout_s=60, door=18895,
                comment='talk to 3849 Deathstalker Adamant, menu 301 line 1 (Horde party): he walks to the Courtyard Door'))
    w['comment'] = ("wait for object 18895 active or gone: the Courtyard Door, after the team's gossip (Ashcrombe for the "
                    "Alliance, Deathstalker Adamant 3849 for the Horde; he walks to it)")
    log.append("  fix: gossip 3850 Sorcerer Ashcrombe (Alliance) and 3849 Deathstalker Adamant (Horde) before the Courtyard "
               "Door wait, one row per team, both naming door 18895")
    # Legs 5 and 6 walk round the stables yard to the stairs (leg 5 pull group 3 -> 4, and leg 6 to Odo); leg 5 comes back
    # (7 -> 8). On the way out one point, -260.5 2283.2 80.3, is off this world's navmesh (live run 5, 2026-11-24: paused
    # at step 121 "not on walkable ground"); the way back passes the same spot at -234.1 2272.0 78.0. Each way out takes
    # the way back's point.
    out5 = [s for s in steps if s['kind'] == 'move' and abs(s['x'] + 260.549) < 0.01 and abs(s['y'] - 2283.210) < 0.01]
    back5 = [s for s in steps if s['leg'] == 5 and s['kind'] == 'move' and abs(s['x'] + 234.118) < 0.01
             and abs(s['y'] - 2271.990) < 0.01]
    assert sorted(s['leg'] for s in out5) == [5, 6] and len(back5) == 1, 'stables yard points'
    for s in out5:
        s.update(x=back5[0]['x'], y=back5[0]['y'], z=back5[0]['z'])
    log.append("  fix: legs 5 and 6: the stables yard point off the navmesh (-260.5 2283.2) takes leg 5's way back point")
    # The same ledge point off the entrance gallery (-233.3 2133.3 83.4, Turtle's navmesh) is on leg 5's way back down and
    # leg 6's way up (live run 6, 2026-11-24: paused at step 184, "no navmesh route reaches it"). The points on either
    # side (z 81.4 and z 87) are walkable, so only the ledge point goes.
    ledge = [s for s in steps if s['kind'] == 'move' and abs(s['x'] + 233.333) < 0.01 and abs(s['y'] - 2133.333) < 0.01
             and abs(s['z'] - 83.402) < 0.05]
    assert sorted(s['leg'] for s in ledge) == [5, 6], 'gallery ledge points'
    for s in ledge:
        steps.remove(s)
    renumber_leg(steps, units, 5)
    renumber_leg(steps, units, 6)
    log.append("  fix: legs 5 and 6: the gallery ledge point -233.3 2133.3 83.4 (Turtle's navmesh) dropped")


# Creatures nobody can fight in this world (unit_flags IMMUNE_TO_PC 256): as pack members a pull would wait for a kill that
# cannot happen. They leave the unit rows and every entry list, like a creature that is not in this world.
NEVER_KILLABLE = {
    10000: "Arugal on Shadowfang Keep's courtyard wall, an event NPC (live run 3, 2026-11-23: leg 5 pull group 3 paused "
           "twice, 'a fight lasted more than 180 s (kept on by nothing hostile engaged)')",
}

# Bosses this world spawns but cannot be fought: the spawn's unit flags hold them (Fairbanks lies on his altar with
# UNINTERACTIBLE + STUNNED) and no core script clears them, so a boss step would wait on an attack that never comes.
# The step and its unit rows go; a spawn this world makes fightable again needs its step back.
UNFIGHTABLE_BOSSES = {
    4542: "flags 0x22040000 (uninteractible, stunned); the core never clears them; put the step back if ForeverCore "
          "spawns him fightable",
}

# Bosses with no creature row that this world's scripts bring in: their boss steps stay.
EVENT_BOSSES = {
    1853: "Gandling: summoned after the six Scholomance chamber bosses die",
    10808: "Timmy: summoned by Crimson Guardsman spawn 20054070 on death",
    10439: "Ramstein: summoned after the slaughterhouse abominations die",
    10813: "Balnazzar: Grand Crusader Dathrohan (10812) turns into him in the fight (Stratholme)",
    # Turtle-route plans (--from-steps): each entry is summoned by the instance script named.
    7273: "Gahz'rilla: the gong (object 141832, Mallet 9240) summons him (classic_instance_zulfarrak)",
    7275: "Shadowpriest Sezz'ziz: the pyramid event summons him at 1889.23 1207.72 (classic_instance_zulfarrak)",
    14515: "High Priestess Arlokk: the arena gong summons her",
    12018: "Majordomo Executus: the seventh rune summons him (boss_majordomo_executus)",
    11502: "Ragnaros: Majordomo's dialogue summons him (boss_majordomo_executus)",
    15989: "Sapphiron: the Naxxramas wing event brings him in (classic_boss_sapphiron)",
}

def fix_razorfen_kraul(steps, units, log):
    """Route fixes to the Turtle plan for this world's mesh.

    Leg 4 pull group 9 approach (TBF #829). The Turtle route reaches the packs of pull groups 9 and 10 (z 56, 55) from a
    ledge: four `approach` moves at z 77.8 -> 73.1 along y 1801 -> 1797 (x 1989.7 -> 1970.9), then a drop to the pack. This
    world's mesh has no floor there: the nearest floor under those points is z 108.3 / 101.8 / 95.3 / 90.0 (the points hang
    20-30 yd off it) and the pack's floor is a separate pocket with no link from the ledge side (live runs 2026-12-03: the
    hop loop never got within 60 yd of step 152 and paused 3 times in a row). The only walkable way in is the long way round
    the mesh: pull group 0's stand, back down the entry route and round through the south (2155 1493, 2043 1479, 2028 1523),
    then up the z 55-65 corridor the leg's own `approach path` rows walk the other way afterwards (forever path-check, map 47:
    complete, 1147 yd). The four ledge moves are replaced by waypoints of that route (every corner of the mesh path, one
    every ~45 yd), so each hop is a short sight line and the 8-hop cap counts progress along it.

    Leg 4 -> leg 5. Leg 4 ends at pull group 11 in the rotthorn pocket, below the rim; leg 5 opens at the agathelos den
    entry 2090.7 1922.9 66.3, 189 yd away. The walker's route from the pocket to the den entry is the 1158-yd one that
    stops 26.5 yd short, so a live run's party could not get nearer than 195 yd and paused at the leg's first move after
    8 approach hops. The den's floor is reached by the corridor the plan walks the other way in legs 7 and 8: the route
    from the leg's own pull group 0 and 1 stands (2089.82 1750.24, 2092.61 1774.1, the corridor's south mouth) up past the
    leg 7 via point 2110.1 1827.2 to the leg 8 corner over the den (2112 1877.3), then down to the den. The pocket stands
    26.6 yd from that leg's pull group 0 stand, so the tail of leg 4 gets four move rows on points the plan already
    carries: 26.6, 24.0, 51.1, 50.7 and 50.7 yd to the leg 5 point (each a complete walk on map 47; the drops are 7.6 yd
    over 51 yd and 6.5 yd over 51 yd, a slope rather than a ledge).

    That corridor passes the leg 8 pull group 0 pack: its two 4623 spawns (2105.5 and 2112.4 1822.5) stand 5.2 and 6.6 yd
    from the 2110.1 1827.2 waypoint, and leg 8 is not cleared yet, so the walk aggroed the pack mid-move. It is the only
    way into the den, so the pack is cleared on the way: the leg 8 pull row itself (same stand 2108.93 1822.5, same
    radius 13.5, same entry) is inserted right before that waypoint, and the pack's two unit rows move to it (`.tb plan
    check` matches a spawn to one row of the plan). Leg 8's own pull of group 0 stays: it finds the units gone and clears
    at once (DungeonRunPolicy.h, WaitForPatroller: a pull step with no unit in reach is cleared as before).

    Leg 0 pull group 10 (z 80 platform). Turtle's route walks straight from pull group 9's pocket to the pack, but this
    world's mesh has no walk up there: the row's walk goes round the lower floor and the east ramp, and the pull picked
    the lower floor's strays of the same entries before the pack 16 z above the party came into reach (#877). The plan
    walks to the platform a second time on its own route: after the lower floor's packs (16-19) its 'pull group 20
    approach' move stands at 2110.0 1600.0 82.1, 6.2 yd from the row's point and 1.4 yd above the pack's own floor, and
    its 'pull group 23 approach' move returns to the same stand. The row (its point, radius, entries and unit rows)
    moves right after that stand, so the pack is pulled from where the route already stands; no detour is walked, and
    no move point on the way stands within 15 yd of a pack a later step owns (the stand is the pack's own pull's).
    Pull group 11's 4516 (2115.3 1580.9) is one pack with it (19.3 yd from the pack's 4442, same floor): its unit row
    joins the row and the radius grows to cover it, so the whole camp is pulled once at the stand instead of that 4516
    being pulled on its own 20 yd from the pack it would wake."""
    way = [
        (2113.330, 1709.870, 81.620), (2128.710, 1666.110, 82.650), (2161.900, 1631.510, 81.920),
        (2177.160, 1585.890, 78.640), (2170.300, 1538.160, 72.200), (2155.490, 1492.810, 68.030),
        (2125.300, 1456.180, 66.660), (2078.640, 1446.510, 66.940), (2043.200, 1479.300, 68.530),
        (2028.440, 1522.570, 79.720), (2055.200, 1559.730, 68.520), (2061.730, 1606.030, 62.750),
        (2067.970, 1653.620, 61.710), (2107.960, 1674.400, 59.150), (2150.150, 1696.060, 57.210),
        (2115.870, 1727.590, 53.390), (2074.690, 1707.600, 57.410), (2045.310, 1743.160, 60.770),
        (2069.130, 1782.050, 57.380), (2094.110, 1846.800, 50.810), (2046.860, 1855.210, 55.850),
    ]
    old = sorted((s for s in steps if s['leg'] == 4 and s['kind'] == 'move' and s['comment'] == 'pull group 9 approach'),
                 key=lambda s: s['seq'])
    if old:
        assert len(old) == 4 and [s['seq'] for s in old] == list(range(old[0]['seq'], old[0]['seq'] + 4)), 'leg 4 pull group 9 approach'
        first = old[0]['seq']
        for s in old:
            steps.remove(s)
        for s in steps:
            if s['leg'] == 4 and s['seq'] > first:
                s['seq'] -= 4
        for u in units:
            if u['leg'] == 4 and u['seq'] > first:
                u['seq'] -= 4
        for i, (x, y, z) in enumerate(way):
            insert_step(steps, units, 4, first + i, dict(kind='move', x=x, y=y, z=z,
                        comment='pull group 9 approach (the walkable way round: this world has no ledge route)'))
        log.append(f"  fix: leg 4 pull group 9 approach: {len(old)} ledge moves (no floor, z 77.8-73.1) replaced by {len(way)} mesh waypoints")

    den_comment = 'leg 5 approach (the walkable way round: the den corridor)'
    to5 = step_at(steps, 5, 0)
    leg4 = sorted((s for s in steps if s['leg'] == 4), key=lambda s: s['seq'])
    if not any(s['leg'] == 4 and s['comment'] == den_comment for s in steps):
        assert leg4[-1]['kind'] == 'pull' and str(leg4[-1]['comment']).startswith('pull group ') \
            and to5['kind'] == 'move' and abs(to5['x'] - 2090.7) < 0.01 and abs(to5['y'] - 1922.9) < 0.01, 'leg 4 -> leg 5'
        # Points the plan already walks: this leg's pull group 0 and 1 stands, then the corridor's leg 7 via point and the
        # leg 8 corner over the den.
        den = [(2089.820, 1750.240, 77.730), (2092.610, 1774.100, 78.280),
               (2110.100, 1827.200, 80.400), (2112.000, 1877.333, 72.820)]
        for i, (x, y, z) in enumerate(den):
            insert_step(steps, units, 4, leg4[-1]['seq'] + 1 + i, dict(kind='move', x=x, y=y, z=z, comment=den_comment))
        log.append(f"  fix: leg 4 -> leg 5: the {leg4[-1]['x']:.1f} {leg4[-1]['y']:.1f} -> {to5['x']:.1f} {to5['y']:.1f} "
                   f"walk (a {math.dist((leg4[-1]['x'], leg4[-1]['y'], leg4[-1]['z']), (to5['x'], to5['y'], to5['z'])):.0f} "
                   f"yd no-walk row) gets {len(den)} waypoints of the den corridor the plan already walks, at most 60 yd apart")
    # The 2110.1 1827.2 waypoint stands 5.2 and 6.6 yd from the leg 8 pull group 0 spawns and leg 8 is not cleared yet, so
    # the walk would aggro that pack mid-move. The corridor is the only way in, so the pack is cleared on the way: leg 8's
    # own pull row (same stand, radius and entry) goes right before the waypoint, and its unit rows move with it (.tb plan
    # check matches a spawn to one row of the plan, and a step whose members are gone needs none). Leg 8's row stays: it
    # finds its units gone and clears at once.
    on_the_way = "pull group 0 (leg 8's pack, cleared on the way in: the corridor walks through it)"
    if not any(s['leg'] == 4 and s['kind'] == 'pull' and s['comment'] == on_the_way for s in steps):
        pack = next(s for s in steps if s['leg'] == 8 and s['kind'] == 'pull' and s['comment'] == 'pull group 0')
        moved = [u for u in units if (u['leg'], u['seq']) == (8, pack['seq'])]
        assert len(moved) == 2 and {u['entry'] for u in moved} == {4623}, 'leg 8 pull group 0 units'
        units[:] = [u for u in units if (u['leg'], u['seq']) != (8, pack['seq'])]
        seq = next(s['seq'] for s in steps if s['leg'] == 4 and s['comment'] == den_comment
                   and abs(s['x'] - 2110.1) < 0.01 and abs(s['y'] - 1827.2) < 0.01)
        row = {c: v for c, v in pack.items() if c not in ('plan', 'leg', 'seq')}
        row['comment'] = on_the_way
        insert_step(steps, units, 4, seq, row)
        for u in moved:
            units.append(dict(u, leg=4, seq=seq))
        log.append(f"  fix: leg 4: the leg 8 pull group 0 row (4623 at {pack['x']:.1f} {pack['y']:.1f}, radius "
                   f"{pack['radius']:.1f}) goes before the corridor waypoint 2110.1 1827.2, with its {len(moved)} unit rows: "
                   f"the walk passes 5.2 and 6.6 yd from the spawns, so the pack is cleared on the way in, not aggroed mid-move")

    # Leg 0 pull group 10 (4442/4519/4516 on the z 80 platform). The row's place after pull group 9's pocket has no
    # walk up to the platform in this world's mesh: its own walk goes round the lower floor and the east ramp, and the
    # pull picked the strays of the same entries down there before the pack 16 z above the party came into reach
    # (#877). The plan walks to the platform a second time on its own route: after the lower floor's packs (16-19) the
    # 'pull group 20 approach' move stands at 2110.0 1600.0 82.1, 6.2 yd from the row's point and 1.4 yd above the
    # pack's floor, and the plan's 'pull group 23 approach' move returns to the same stand. The row (point, radius,
    # entries and unit rows) moves right after that stand: the pack is pulled from where the route already is, no
    # detour is walked, and every move point between the row's old place and the stand keeps 15 yd from each pack a
    # later step owns (the stand is its own pull's).
    pack10 = next(s for s in steps if s['leg'] == 0 and s['kind'] == 'pull' and s['comment'] == 'pull group 10')
    stand_comment = 'pull group 20 approach'
    stand = next((s for s in steps if s['leg'] == 0 and s['kind'] == 'move' and str(s['comment']) == stand_comment), None)
    assert stand is not None, 'leg 0: the platform stand move is gone'
    if pack10['seq'] != stand['seq'] + 1:  # still after pull group 9: the row has not moved
        later_walks = sorted((s for s in steps if s['leg'] == 0 and s['kind'] in ('move', 'move_direct')
                              and s['seq'] > pack10['seq']), key=lambda s: s['seq'])
        near = next((s for s in later_walks if math.dist((s['x'], s['y'], s['z']),
                    (pack10['x'], pack10['y'], pack10['z'])) <= 40.0 and abs(s['z'] - pack10['z']) <= 2.5), None)
        assert near is stand, 'leg 0: the platform stand is not the first later walk point within 40 yd on its floor'
        rows = [u for u in units if (u['leg'], u['seq']) == (0, pack10['seq'])]
        assert len(rows) == 3 and {u['entry'] for u in rows} == {4442, 4519, 4516}, 'leg 0 pull group 10 units'
        steps.remove(pack10)
        units[:] = [u for u in units if (u['leg'], u['seq']) != (0, pack10['seq'])]
        renumber_leg(steps, units, 0)
        stand = next(s for s in steps if s['leg'] == 0 and s['kind'] == 'move' and str(s['comment']) == stand_comment)
        row = {c: v for c, v in pack10.items() if c not in ('plan', 'leg', 'seq')}
        insert_step(steps, units, 0, stand['seq'] + 1, row)
        for u in rows:
            units.append(dict(u, leg=0, seq=stand['seq'] + 1))
        renumber_leg(steps, units, 0)
        log.append(f"  fix: leg 0 pull group 10 ({pack10['entries']} at {pack10['x']:.1f} {pack10['y']:.1f} "
                   f"{pack10['z']:.1f}, radius {pack10['radius']:.1f}) moves from after pull group 9 to right after the "
                   f"platform stand move {stand['x']:.1f} {stand['y']:.1f} {stand['z']:.1f} ({stand_comment}, "
                   f"{math.dist((pack10['x'], pack10['y'], pack10['z']), (stand['x'], stand['y'], stand['z'])):.1f} yd): "
                   f"the route walks the stand after the lower floor's packs, so the pack is pulled from there")

    # Pull group 11's 4516 (2115.3 1580.9) stands 19.3 yd from pull group 10's 4442 (2101.4 1594.2), on the same
    # platform: one pack for aggro. Pulled on its own the party fought it 20 yd from the platform pack, which joined
    # and wiped it (live 12-04: five deaths to the platform 4442s, anchored on the row at 2115.3 1580.9). Its unit
    # row joins the platform row at the stand and the row's radius grows to cover it: one pull of the whole pack from
    # the stand the route is already at, not two pulls in each other's aggro.
    pack11 = next((s for s in steps if s['leg'] == 0 and s['kind'] == 'pull' and str(s['comment']) == 'pull group 11'),
                  None)
    if pack11 is not None:
        platform = next(s for s in steps if s['leg'] == 0 and s['kind'] == 'pull' and str(s['comment']) == 'pull group 10')
        assert platform['seq'] == stand['seq'] + 1, 'leg 0: pull group 10 is not on the platform stand'
        moved = [u for u in units if (u['leg'], u['seq']) == (0, pack11['seq'])]
        assert len(moved) == 1 and moved[0]['entry'] == 4516, 'leg 0 pull group 11 units'
        apart = math.dist((moved[0]['x'], moved[0]['y'], moved[0]['z']),
                          (platform['x'], platform['y'], platform['z']))
        assert apart < 25.0, 'leg 0 pull group 11: its 4516 is not within the platform pull reach'
        steps.remove(pack11)
        units[:] = [u for u in units if (u['leg'], u['seq']) != (0, pack11['seq'])]
        renumber_leg(steps, units, 0)
        platform = next(s for s in steps if s['leg'] == 0 and s['kind'] == 'pull' and str(s['comment']) == 'pull group 10')
        platform['radius'] = max(float(platform['radius']), math.ceil((apart + 0.5) * 10) / 10)
        for u in moved:
            units.append(dict(u, leg=0, seq=platform['seq']))
        log.append(f"  fix: leg 0 pull group 11 (4516 at {moved[0]['x']:.1f} {moved[0]['y']:.1f} "
                   f"{moved[0]['z']:.1f}) is one pack with pull group 10: {apart:.1f} yd from its point, on its "
                   f"floor. Its unit row joins pull group 10's row at seq {platform['seq']}, which grows to radius "
                   f"{platform['radius']:.1f}: the platform pack is pulled as one at the stand")


def fix_gnomeregan(steps, units, log):
    """The leg 3 wall (pull groups 7-13): a rest to 95 %, one back-off stand per pull, and the patrol and neighbour joins.

    The seven pulls are the descent from the z -291 tier to the z -318 tier: pull groups 10, 11 and 12 stand 16.7 and
    17.4 yd apart and the rest 22-35 yd. Live runs (2026-12-03 and 2026-12-04) reach the ramp bottom with the healer at
    2-15 % mana, and the packs chain: the run leader's own stand ring (15-25 yd from the pack centre) lands between two
    packs, a pulled pack's members assist the other one within the core's 10-yd assistance radius
    (Creature::CallAssistance, CreatureFamilyAssistanceRadius), and a death or two per pull in that mana state turns into
    a full wipe (deaths 1 -> 6 in 9 min at the run's steps 151-157, the party back at the instance start).

    The rows fix the pattern without changing a pack:
      * a `rest` row before the first pull carrying kPlanFlagRestFull (1048576): the run's rest gate then holds until
        every member is at 95 % health and 95 % mana (its 60 s cap bounds it), not the ordinary 90/80/60 end lines.
        The 2026-12-04 run rested one second on the row without the flag: the party stood above the ordinary lines.
      * a `move` row right before each pull row, on the cleared ground above its pack, and kPlanFlagStandPull (8192) on
        the pull: the party holds that point; the tank shoots from it, and the pack walks up to the party instead of the
        party standing in the next pack's assistance reach. Each stand is 18-27 yd from its pack's nearest spawn (in the
        tank's shot) and at least 37 yd from every pack of the wall not cleared yet. The stands use the ramp each pull
        sits on, were read on map 90's own mmaps (floor z at every point, the straight line from the stand to the pack on
        walkable polygons, and a complete walk between consecutive stands); their z is the mesh floor under the point.
      * pull group 8's radius is 10 yd instead of the 14.3 yd the re-anchor grew to cover its two units: the Mobile
        Alert System 7849 spawned 10.7 yd from the row's centre (TDB guid 20030144, -772.734 555.942 -291.118), so the
        patrol counted as a pack member and joined pull group 8 in the live run. That spawn's loop passes the stands
        of pull groups 8 and 9 (24.2 and 16.1 yd from it), and it walks into pull group 7's fight, so the patrol is
        pulled alone first: a `move` row at its own waypoint 5 (-828.690 489.572 -303.937, 98.3 yd from the nearest
        wall pack) and a stand-pull `pull` row for 7849, then the rest to full and pull group 7's stand. Pulled after
        the rest, the 7849 fight spent the party's health and mana again and group 7 opened the wall short of the
        full lines. The row's 70 yd radius keeps the whole 177 yd loop inside the step's patroller listing (radius +
        30 = 100 yd, the farthest point 98.6 yd), so the stand-pull gate always lists the patrol and waits for it;
        the straggler pull fetches it after one loop.
      * a `wait_clear` row right after pull group 10, at that pack's own centre with a 12 yd radius: pull group 11's
        stand stands 10.9 yd from the 6232's spawn (TDB guid 20030255, -762.838 625.098 -299.977) and the 6232 joined
        pull group 11 as a second pack in the live run. The wait holds the party on the cleared ground until the 6232
        is dead; pull group 11's own pack is 16.5 yd from the point, outside the radius.

    The rows already hold one pack each (radius 10-17.1 yd). Dark Iron Land Mine 8035 has no spawn row on map 90 in the
    pinned TDB because the wall's Dark Iron Agent 6212 summons it in combat: its SmartAI casts spell 11802 (Dark Iron
    Land Mine) on itself every 20-24 s (TDB `smart_scripts`, entry 6212, id 1, target self), and the spell summons 8035
    at the agent's feet for 1 min. No plan row can pull or wait for it: the pull of the 6212 brings it and the party
    fights it at the stand. The wall's units are 6212 Dark Iron Agent, 6234 Mechanized Guardian and 6232 Arcane
    Nullifier X-21; the plan's crowd-control lists cannot mark the two mechanical ones, and the live runs show the
    automatic crowd control on with no mark on the wall, so no cc row is added."""
    # (pull group, the stand x/y/z on the ramp above its pack, the unit entries of the pack in the export)
    wall = [
        ('pull group 7', (-711.0, 529.0, -281.977), [6212, 6234]),
        ('pull group 8', (-753.0, 542.0, -290.460), [6212, 6234]),
        ('pull group 9', (-775.8, 578.0, -290.43), [6212]),
        ('pull group 10', (-768.0, 606.0, -293.578), [6232]),
        ('pull group 11', (-769.0, 617.0, -296.085), [6234]),
        ('pull group 12', (-761.0, 631.0, -299.949), [6212, 6234]),
        ('pull group 13', (-748.0, 697.0, -317.468), [6212, 6232]),
    ]
    rest_comment = 'rest to the full lines before the wall'
    patrol_7849 = (-772.734, 555.942, -291.118)  # its spawn on map 90, guid 20030144 (paths-map90 path 800301440)
    patrol_stand = (-828.690, 489.572, -303.937)  # waypoint 5 of that path, the loop's middle
    first_seq = None
    for group, (x, y, z), want in wall:
        pull = next((s for s in steps if s['leg'] == 3 and s['kind'] == 'pull'
                     and str(s['comment']) == group), None)
        if pull is None:
            pull = next((s for s in steps if s['leg'] == 3 and s['kind'] == 'pull'
                         and str(s['comment']).startswith(group + ';')), None)
        assert pull is not None, group
        assert sorted(int(e) for e in str(pull['entries']).split(',') if e.strip()) == want, group
        if first_seq is None:
            first_seq = pull['seq']
        stand_comment = group + ' approach (back-off stand: the party waits here, the pack walks up to it)'
        have = next((s for s in steps if s['leg'] == 3 and s['kind'] == 'move' and s['comment'] == stand_comment), None)
        if have is None:
            insert_step(steps, units, 3, pull['seq'], dict(kind='move', x=x, y=y, z=z, comment=stand_comment))
            log.append(f"  fix: leg 3 {group}: a stand row at {x:.1f} {y:.1f} {z:.1f} before the pull, "
                       f"{math.dist((x, y, z), (pull['x'], pull['y'], pull['z'])):.1f} yd from the pack's centre")
        elif (have['x'], have['y'], have['z']) != (x, y, z):
            # A shipped file (or an older fix) holds the stand elsewhere: the table above is the stand (TBF #919).
            log.append(f"  fix: leg 3 {group}: the stand row moves from {float(have['x']):.1f} {float(have['y']):.1f} "
                       f"{float(have['z']):.1f} to {x:.1f} {y:.1f} {z:.1f}")
            have['x'], have['y'], have['z'] = x, y, z
        if not (pull['flags'] & 8192):
            pull['flags'] = int(pull['flags']) | 8192
        if not str(pull['comment']).endswith('; stand pull'):
            pull['comment'] = str(pull['comment']) + '; stand pull'
        own = [u for u in units if (u['leg'], u['seq']) == (3, pull['seq'])]
        assert own, group
        if group == 'pull group 8':
            centre = (pull['x'], pull['y'], pull['z'])
            cover = max(math.dist((u['x'], u['y'], u['z']), centre) for u in own)
            patrol_yd = math.dist(patrol_7849, centre)
            assert cover <= 10.0, (group, cover)
            assert patrol_yd > 10.0, (group, patrol_yd)
            if pull['radius'] > 10.0:
                log.append(f"  fix: leg 3 {group}: radius {float(pull['radius']):.1f} -> 10.0 (its units within "
                           f"{cover:.1f} yd; the Mobile Alert System 7849 spawn {patrol_yd:.1f} yd out is a patrol, "
                           f"not a pack member: the stand pull's gate waits for it)")
                pull['radius'] = 10.0
    # The rest row goes before the wall's first stand row; it does not walk anywhere, so its point is the row before
    # it. The flag makes it a rest to 95 %, not the ordinary lines. It stands after the 7849 pair (below): the party
    # rests where it fought the patrol, so group 7 opens the wall on the full lines instead of on the health and mana
    # that fight left. (While the rest came first, the 7849 fight spent it before group 7's pull.)
    rest = next((s for s in steps if s['leg'] == 3 and s['kind'] == 'rest' and s['comment'] == rest_comment), None)
    if rest is None:
        insert_step(steps, units, 3, first_seq,
                    dict(kind='rest', x=patrol_stand[0], y=patrol_stand[1], z=patrol_stand[2], flags=1048576,
                         comment=rest_comment))
        rest = next(s for s in steps if s['leg'] == 3 and s['kind'] == 'rest' and s['comment'] == rest_comment)
        log.append("  fix: leg 3: a rest-to-full row before the wall (the party rests on the 7849 waypoint it fought "
                   "at, then walks the wall's stands)")
    elif not int(rest['flags']) & 1048576:
        rest['flags'] = int(rest['flags']) | 1048576
        log.append("  fix: leg 3: the rest row before the wall carries the rest-to-full flag (1048576)")
    # The 7849 that spawns 10.7 yd from pull group 8 walks a 177 yd loop (spawn -772.734 555.942 -> the far point
    # -861.123 397.329 and back) whose lane passes 24.2 and 16.1 yd from the stands of pull groups 8 and 9, so the
    # party would meet it at the wall. It is pulled alone first, at its own waypoint 5 (the loop's middle, 98.3 yd
    # from the nearest wall pack), and then the party rests to full before pull group 7's stand: pulled later it
    # joined pull group 7's fight (try 1) or pull group 8's (try 2) in the 2026-12-04 live runs. The 70 yd radius
    # keeps the whole loop inside the step's patroller listing (radius + 30 = 100 yd, the farthest point 98.6 yd), so
    # the stand-pull gate always lists the patrol and waits for it.
    patrol_pull_comment = 'Mobile Alert System 7849 (pulled alone before the wall: 10.7 yd from pull group 8)'
    patrol_radius = 70.0  # its whole loop stays inside the step's patroller listing (radius + 30 yd)
    pull7 = next(s for s in steps if s['leg'] == 3 and s['kind'] == 'pull'
                 and str(s['comment']).startswith('pull group 7'))
    stand7 = next(t for t in steps if t['leg'] == 3 and t['kind'] == 'move' and t['seq'] == pull7['seq'] - 1)
    # Its own waypoint must stand clear of the two packs the party pulls first: the live run met it in group 7's fight.
    for group in ('pull group 7', 'pull group 8'):
        other = next(s for s in steps if s['leg'] == 3 and s['kind'] == 'pull'
                     and str(s['comment']).startswith(group))
        own = [u for u in units if (u['leg'], u['seq']) == (3, other['seq'])]
        assert own, group
        near = min(math.dist(patrol_stand, (u['x'], u['y'], u['z'])) for u in own)
        assert near >= 25.0, (group, near)
    leg3_order = [t for t in sorted(steps, key=lambda t: (t['leg'], t['seq'])) if t['leg'] == 3]
    at7 = leg3_order.index(stand7)
    in_place = (at7 >= 4 and leg3_order[at7 - 1]['kind'] == 'rest'
                and leg3_order[at7 - 1]['comment'] == rest_comment
                and leg3_order[at7 - 2]['kind'] == 'pull' and str(leg3_order[at7 - 2]['entries']) == '7849'
                and leg3_order[at7 - 3]['kind'] == 'move'
                and str(leg3_order[at7 - 3]['comment']).startswith('Mobile Alert System 7849'))
    if not in_place:
        # An export (or an older fix) holds the pair elsewhere (after pull group 7, or after the rest): take it out and
        # put it before the rest row, which is right before group 7's stand. Its unit rows go with it; the leg is
        # renumbered dense again.
        old = [t for t in steps if t['leg'] == 3 and (str(t['entries']) == '7849' or
               (t['kind'] == 'move' and str(t['comment']).startswith('Mobile Alert System 7849')))]
        old_seqs = {(t['leg'], t['seq']) for t in old}
        for t in old:
            steps.remove(t)
        units[:] = [u for u in units if (u['leg'], u['seq']) not in old_seqs]
        if old:
            renumber_leg(steps, units, 3)
        anchor = rest['seq']
        insert_step(steps, units, 3, anchor,
                    dict(kind='move', x=patrol_stand[0], y=patrol_stand[1], z=patrol_stand[2],
                         comment='Mobile Alert System 7849 approach (its own waypoint 5, 98.3 yd from the wall)'))
        insert_step(steps, units, 3, anchor + 1,
                    dict(kind='pull', x=patrol_stand[0], y=patrol_stand[1], z=patrol_stand[2], radius=patrol_radius,
                         flags=8192, entries='7849', comment=patrol_pull_comment))
        units.append(dict(plan=steps[0]['plan'], leg=3, seq=anchor + 1, idx=0, entry=7849,
                          x=patrol_7849[0], y=patrol_7849[1], z=patrol_7849[2], role='patrol', comment=''))
        nearest = min(math.dist(patrol_stand, (p['x'], p['y'], p['z']))
                      for p in steps if p['leg'] == 3 and p['kind'] == 'pull' and str(p['entries']) != '7849')
        log.append("  fix: leg 3: the Mobile Alert System 7849 (guid 20030144, 10.7 yd from pull group 8) is pulled "
                   f"alone before the rest and pull group 7's stand, from its own waypoint 5 "
                   f"({patrol_stand[0]:.1f} {patrol_stand[1]:.1f} {patrol_stand[2]:.1f}), {nearest:.1f} yd from the "
                   f"nearest wall pull; radius {patrol_radius:.0f} yd keeps its whole 177 yd loop in the step's "
                   "patroller listing")
    else:
        for s in steps:
            if s['leg'] == 3 and s['kind'] == 'pull' and str(s['entries']) == '7849':
                s['radius'] = patrol_radius
    # The rest happens where the 7849 pull left the party (the row does not walk anywhere): its point is that waypoint.
    rest['x'], rest['y'], rest['z'] = patrol_stand
    # The 6232 of pull group 10's pack is 10.9 yd from pull group 11's stand: a live run left it alive and it joined
    # pull group 11 as a second pack. The wait_clear row holds the party on the cleared ground until it is dead.
    g10 = next(s for s in steps if s['leg'] == 3 and s['kind'] == 'pull'
               and str(s['comment']).startswith('pull group 10'))
    g11 = next(s for s in steps if s['leg'] == 3 and s['kind'] == 'pull'
               and str(s['comment']).startswith('pull group 11'))
    clear_comment = 'previous pack clear before the next stand (a 6232 left behind joined pull group 11)'
    if not any(s['leg'] == 3 and s['kind'] == 'wait_clear' and s['comment'] == clear_comment for s in steps):
        g11_own = [u for u in units if (u['leg'], u['seq']) == (3, g11['seq'])]
        assert g11_own, 'pull group 11 units'
        gap = min(math.dist((u['x'], u['y'], u['z']), (g10['x'], g10['y'], g10['z'])) for u in g11_own)
        assert gap > 12.0, gap
        insert_step(steps, units, 3, g10['seq'] + 1, dict(kind='wait_clear', x=g10['x'], y=g10['y'], z=g10['z'],
                    radius=12.0, comment=clear_comment))
        log.append(f"  fix: leg 3: a wait_clear row after pull group 10 at its pack centre (12 yd, pull group 11's "
                   f"own pack {gap:.1f} yd out) so a left-behind 6232 dies before the next stand")


# The pull groups whose stand the run computes itself: on map 3039's mesh that stand lands off the floor (under a
# stair, inside the rock, or under the storey above), so the run's walk cannot complete to it and stops. Each row
# below gives the group an approach point on the floor where the walk from the party's spot completes: the nearest
# one the walk reaches, clear of the packs not cleared yet.
KROLDOK_APPROACHES = (
    (0, 4, (-7526.7056, -3746.284, 143.957),
     "pull group 4 approach (the run's derived stand -7532.1 -3747.0 142.0 stands 2.6 yd under the floor "
     "with no walk to it; this floor point 5.5 yd out is the nearest the party's walk completes)"),
    (0, 12, (-7488.0000, -3851.2000, 137.6703),
     "pull group 12 approach (the run's derived stand -7487.1 -3854.8 130.9 stands 3.4 yd under the floor "
     "with no walk to it; this floor point 7.8 yd out is the nearest the party's walk completes)"),
    (2, 4, (-7312.2866, -3995.0090, 264.4987),
     "pull group 4 approach (the run's derived stand -7312.3 -3997.0 249.6 stands 14.9 yd under the upper "
     "floor; this floor point above it is the nearest the party's walk completes)"),
    (2, 11, (-7309.4712, -4232.6313, 250.0395),
     "pull group 11 approach (the run's derived stand -7306.9 -4230.1 239.8 cannot be walked to; this floor "
     "point 10.8 yd out is the nearest the party's walk completes)"),
    (3, 3, (-7364.0801, -4408.8315, 167.8212),
     "pull group 3 approach (the run's derived stand -7365.1 -4409.2 168.0 stands 0.2 yd off the floor and "
     "the walk cannot complete to it; this floor point 1.1 yd out is the nearest the walk completes)"),
    (4, 1, (-7145.6885, -4437.4478, 183.7317),
     "pull group 1 approach (the run's derived stand -7144.7 -4439.4 202.3 stands 18.7 yd above the floor; "
     "this floor point is the nearest the party's walk completes outside the pack, 12.2 yd from its nearest member)"),
    (4, 3, (-7200.2437, -4395.4048, 242.1005),
     "pull group 3 approach (the run's derived stand -7202.7 -4390.8 226.8 cannot be walked to; this floor "
     "point 16.9 yd out is the nearest the party's walk completes)"),
    (4, 7, (-7227.7583, -4301.4053, 188.9617),
     "pull group 7 approach (the run's derived stand -7225.7 -4301.4 199.9 stands 11.2 yd above the floor; "
     "this floor point is the nearest the party's walk completes)"),
    (4, 8, (-7102.9189, -4269.1616, 207.9686),
     "pull group 8 approach (the run's derived stand -7121.5 -4258.9 205.9 cannot be walked to; this floor "
     "point 21.4 yd out is the nearest the party's walk completes)"),
)


def fix_kroldok_stronghold(steps, units, log):
    """The pull groups whose run-computed stand lands off the map's mesh (every one the plan check reports).

    A pull group the plan gives no approach point is fought from a stand the player-led run computes on the line
    from the party to the pack. On map 3039's mesh several of those stands land under the floor or the storey
    above (leg 0 pull groups 4 and 12, leg 2's 4 and 11, leg 3's 3, leg 4's 1, 3, 7 and 8): the run's walk
    answers partial and stops before the pack. Each gets a move row at a floor point the walk from the party's
    spot completes, 12-30 yd from its own pack and at least 25 yd from every pack not cleared yet, so the run
    walks the row and pulls from the floor instead of deriving a stand under the mesh.

    The points are checked on map 3039's ForeverCore tiles with the run's own route (forever-agent plan-check
    --forever): 67 walk hops planned, 0 the walk cannot complete."""
    for leg, n, stand, comment in KROLDOK_APPROACHES:
        pull = next(s for s in steps if s['leg'] == leg and s['kind'] == 'pull'
                    and re.match(r'pull group %d(;|$)' % n, str(s['comment'])))
        own = [u for u in units if (u['leg'], u['seq']) == (leg, pull['seq'])]
        assert own, (leg, n, 'units')
        near = min(math.dist(stand, (u['x'], u['y'], u['z'])) for u in own)
        assert 12.0 <= near <= 30.0, (leg, n, near)
        later = [(u['x'], u['y'], u['z']) for u in units if (u['leg'], u['seq']) > (leg, pull['seq'])]
        assert later and min(math.dist(stand, q) for q in later) >= 25.0, (leg, n)
        have = next((s for s in steps if s['leg'] == leg and s['kind'] == 'move'
                     and s['seq'] == pull['seq'] - 1), None)
        if have is None:
            insert_step(steps, units, leg, pull['seq'],
                        dict(kind='move', x=stand[0], y=stand[1], z=stand[2], comment=comment))
            log.append(f"  fix: leg {leg} pull group {n}: an approach move at {stand[0]:.1f} {stand[1]:.1f} "
                       f"{stand[2]:.1f} before the pull, {near:.1f} yd from its pack and "
                       f"{min(math.dist(stand, q) for q in later):.1f} yd from the nearest pack not cleared yet")
        else:
            have['x'], have['y'], have['z'] = stand
            have['comment'] = comment
            log.append(f"  fix: leg {leg} pull group {n}: the approach move before the pull is the checked point "
                       f"{stand[0]:.1f} {stand[1]:.1f} {stand[2]:.1f}")


def fix_blackfathom_deeps(steps, units, log):
    """The instance entrance to the first pool: the route the world's own mesh walks.

    The exported leg 0 opens on the Ghamoo-ra pool's floor (-323.85 193.84 -64.68), 203 yd from the instance entrance
    (-150.234 106.594 -39.779): a start there refused the run (AiPlayerbot.ReactDistance) and the party had to be
    teleported onto the pool. The mesh's walk from the entrance to the pool's surface is the entrance corridor, the
    south cave, the west tunnel and back east over the water, 401.5 yd; every hop below is one `forever path-check`
    complete on map 48's ForeverCore mesh (the points are the mesh route's own corners, at most 31 yd apart). The walk
    ends on the surface straight above the pool point, and the plan's own move to the pool point follows: with the swim
    mode its z is lifted to the surface, so the last hop is the 4 yd swim onto the point.

    The entrance row is what a start at the entrance measures against (0 yd), so `.tb run start ... blackfathom_deeps`
    now walks the party in instead of requiring a teleport.

    The mesh has one route in, and it runs through the gallery leg 2 pulls: seven of leg 2's pull groups (0, 5, 6, 40, 41,
    43 and 44: the packs of 4815, 4818 and 4821) leave a unit row 1.3-12.4 yd from a walk point, so the party would walk
    into them with no pull order. The walk stays the mesh's own corners (the gallery is a cave corridor with no floor 15
    yd to the side); instead each of those packs is cleared on the way in: the pack's own leg 2 pull row (same stand,
    same radius, same entries) goes before the walk point nearest it, and its unit rows move with it."""
    first = step_at(steps, 0, 0)
    if first['kind'] == 'move' and abs(first['x'] + 150.234) < 0.01 and abs(first['y'] - 106.594) < 0.01:
        log.append("  fix: the entry walk is already in the plan (leg 0 seq 0 is the instance entrance)")
    else:
        assert first['kind'] == 'move' and abs(first['x'] + 323.85) < 0.01 and abs(first['y'] - 193.84) < 0.01 \
            and abs(first['z'] + 64.68) < 0.01, 'leg 0 seq 0 is not the pool point'
        walk = [
            (-150.234, 106.594, -39.779), (-164.14, 87.04, -44.58), (-173.33, 74.40, -45.11),
            (-190.13, 56.53, -50.98), (-202.40, 47.20, -52.04), (-221.33, 39.73, -53.11),
            (-227.19, 39.77, -53.18), (-231.18, 40.07, -50.18), (-235.17, 40.37, -53.30),
            (-239.20, 40.80, -53.11), (-255.62, 52.21, -53.35), (-276.80, 66.93, -57.91),
            (-296.94, 66.40, -57.91), (-317.07, 65.87, -57.91), (-328.53, 82.40, -57.91),
            (-335.58, 86.19, -57.91), (-344.80, 87.47, -50.44), (-345.33, 93.87, -47.78),
            (-341.33, 106.67, -50.44), (-356.09, 130.46, -51.44), (-368.74, 150.86, -49.29),
            (-373.33, 165.33, -55.24), (-370.40, 180.00, -55.78), (-350.40, 194.93, -55.78),
            (-320.00, 192.00, -55.78), (-323.85, 193.84, -55.78),
        ]
        for i, (x, y, z) in enumerate(walk):
            where = 'the instance entrance' if i == 0 else (
                'the pool edge above the pool point' if i == len(walk) - 1 else 'entry walk')
            insert_step(steps, units, 0, i, dict(kind='move', x=x, y=y, z=z, comment=where))
        log.append(f"  fix: leg 0: {len(walk)} entry walk moves from the instance entrance to the pool edge above the pool "
                   f"point (the mesh route, 401.5 yd)")

    # Each pack the walk passes is pulled on the way in. The pull row keeps its own stand, radius and entries (tuned in game
    # for leg 2), so nothing is invented; only its place in the route changes, and its unit rows move with it (a spawn is
    # one row of the plan). Leg 2's row stays and finds its units gone: it clears at once.
    marker = "cleared on the way in"
    if any(str(s['comment']).startswith(marker) and s['leg'] == 0 for s in steps):
        log.append("  fix: the entry walk already pulls the packs it passes")
        return
    walk_pts = sorted((s for s in steps if s['leg'] == 0 and s['kind'] == 'move'), key=lambda s: s['seq'])
    by_step = defaultdict(list)
    for u in units:
        by_step[(u['leg'], u['seq'])].append(u)
    picks = []
    for s in sorted((s for s in steps if s['kind'] == 'pull' and s['leg'] != 0), key=lambda s: (s['leg'], s['seq'])):
        us = by_step.get((s['leg'], s['seq']))
        if not us:
            continue
        i, yd = min(((i, math.dist((u['x'], u['y'], u['z']), (p['x'], p['y'], p['z'])))
                     for i, p in enumerate(walk_pts) for u in us), key=lambda t: t[1])
        if yd <= NEAR_YD:
            picks.append((i, yd, s))
    picks.sort(key=lambda t: (t[0], t[1]))
    for i, yd, s in picks:
        point = walk_pts[i]
        # The walk point's seq moves with every pull inserted before it: look it up again for each one.
        seq = next(p['seq'] for p in steps if p['leg'] == 0 and p['kind'] == 'move'
                   and abs(p['x'] - point['x']) < 0.01 and abs(p['y'] - point['y']) < 0.01 and abs(p['z'] - point['z']) < 0.01)
        row = {c: v for c, v in s.items() if c not in ('plan', 'leg', 'seq')}
        row['comment'] = f"{marker}: leg {s['leg']} {s['comment']}"
        insert_step(steps, units, 0, seq, row)
        moved = [u for u in units if (u['leg'], u['seq']) == (s['leg'], s['seq'])]
        for u in moved:
            units.remove(u)
            units.append(dict(u, leg=0, seq=seq))
        log.append(f"  fix: leg 0: leg {s['leg']} {s['comment']} ({s['entries']}) goes before the entry walk point "
                   f"{point['x']:.1f} {point['y']:.1f}, {yd:.1f} yd from its pack, with its {len(moved)} unit rows")


# Fixes made after a plan's migration was applied. The exporter's run applies PLAN_FIXES then these; a re-anchor of the
# applied file (--applied-input) applies only these, because PLAN_FIXES asserts the exporter's own input.
LATER_FIXES = {}  # none yet: the leg 6 lane reorder (TBF #1078 rounds 2-3) was reverted and is tracked in its own issue
# --applied-input re-anchors an applied migration; only plans whose applied rows are re-anchored this way are allowed (any other
# plan's applied rows would lose their scripted pulls to the pruning: Stratholme Undead's wave pull, TBF #1078 Codex medium)
APPLIED_INPUT_PLANS = {'shadowfang_keep'}

PLAN_FIXES = {
    'razorfen_kraul': fix_razorfen_kraul,
    'gnomeregan': fix_gnomeregan,
    'kroldok_stronghold': fix_kroldok_stronghold,
    'deadmines': fix_deadmines,
    'shadowfang_keep': fix_shadowfang_keep,
    'blackfathom_deeps': fix_blackfathom_deeps,
}

# Scarlet Monastery Cathedral (#959): the packs leg 0's route walks past are cleared on the way in.
# A pack counts when one of its units stands within CATHEDRAL_NEAR_YD of a leg-0 move point (a Cathedral elite aggroes from
# about 20 yd; the 4303s of the live run joined a fight 21.5 yd from the route) or when the pull row's footprint (its radius
# plus the run's 10 yd pack clearance, DungeonRunPolicy.h kPackClearanceYd) covers a move point on its floor.
CATHEDRAL_NEAR_YD = 25.0
CATHEDRAL_CLEARANCE_YD = 10.0
CATHEDRAL_FLOOR_DZ = 12.0   # kAggroFloorDz (ai/playerbot/PullAggroEstimatePolicy.h)


def fix_scarlet_cathedral(steps, units, log):
    """Leg 0 is the way to Fairbanks; leg 1 clears the Cathedral back from the nave. The way in runs through the nave's
    packs (17 of leg 1's pull groups stand 2.7-25 yd from a leg-0 move point or have one inside their footprint), so the
    party met them as joiners of whatever it was fighting: live run smcath-dev-2 died at steps 19, 20 (5 deaths) and 22 (5 deaths) to
    Monks, Champions, Centurions and Wizards that were no pack of those steps, and the wipe return found every reached
    point inside the footprint of a pack it had not pulled yet ("every recent point is held by hostiles").

    Each such pack is pulled on the way in instead: its own leg-1 pull row (same stand, radius and entries) goes before
    the leg-0 move point nearest its units, with its unit rows, so the party takes the packs one at a time and the walk
    points behind them are cleared ones. The leg-1 row and its approach moves go (a pull step not reached yet holds the
    points within its radius plus 10 yd for the wipe return, unit rows or not). Nothing is invented: only the place of
    the pull in the route changes."""
    marker = "cleared on the way in"
    if any(str(s['comment']).startswith(marker) and s['leg'] == 0 for s in steps):
        log.append("  fix: leg 0 already pulls the packs it passes")
        return
    walk_pts = sorted((s for s in steps if s['leg'] == 0 and s['kind'] == 'move'), key=lambda s: s['seq'])
    by_step = defaultdict(list)
    for u in units:
        by_step[(u['leg'], u['seq'])].append(u)
    # A pack is pulled before the FIRST walk point that has it in reach (a unit within CATHEDRAL_NEAR_YD, or the row's
    # footprint over the point): the walk before that point is out of its reach, so the pull is the first thing that wakes it.
    picks = []
    for s in sorted((s for s in steps if s['kind'] == 'pull' and s['leg'] != 0), key=lambda s: (s['leg'], s['seq'])):
        us = by_step.get((s['leg'], s['seq']))
        if not us:
            continue
        for i, p in enumerate(walk_pts):
            near = min((math.dist((u['x'], u['y'], u['z']), (p['x'], p['y'], p['z'])) for u in us
                        if abs(u['z'] - p['z']) <= CATHEDRAL_FLOOR_DZ), default=None)
            foot = math.dist((s['x'], s['y'], s['z']), (p['x'], p['y'], p['z']))
            foot_hit = abs(s['z'] - p['z']) <= CATHEDRAL_FLOOR_DZ and foot <= float(s['radius']) + CATHEDRAL_CLEARANCE_YD
            if (near is not None and near <= CATHEDRAL_NEAR_YD) or foot_hit:
                last = walk_pts[i - 1] if i else walk_pts[0]
                from_last = min(math.dist((u['x'], u['y'], u['z']), (last['x'], last['y'], last['z'])) for u in us)
                picks.append((i, from_last, near if near is not None else foot, s))
                break
    # Within one walk point the pack nearest the party's last point goes first.
    picks.sort(key=lambda t: (t[0], t[1]))
    for i, _from_last, yd, s in picks:
        point = walk_pts[i]
        # The walk point's seq moves with every pull inserted before it: look it up again for each one.
        seq = next(p['seq'] for p in steps if p['leg'] == 0 and p['kind'] == 'move'
                   and abs(p['x'] - point['x']) < 0.01 and abs(p['y'] - point['y']) < 0.01 and abs(p['z'] - point['z']) < 0.01)
        row = {c: v for c, v in s.items() if c not in ('plan', 'leg', 'seq')}
        row['comment'] = f"{marker}: leg {s['leg']} {s['comment']}"
        insert_step(steps, units, 0, seq, row)
        moved = [u for u in units if (u['leg'], u['seq']) == (s['leg'], s['seq'])]
        for u in moved:
            units.remove(u)
            units.append(dict(u, leg=0, seq=seq))
        log.append(f"  fix: leg 0: leg {s['leg']} {s['comment']} ({s['entries']}) goes before the walk point "
                   f"{point['x']:.1f} {point['y']:.1f}, {yd:.1f} yd from it, with its {len(moved)} unit rows")
        # The leg-1 row goes (it would find its units gone): a pull step the run has not reached holds the points within its
        # radius plus 10 yd for the wipe return, unit rows or not. Its approach moves (the exporter's "pull group N approach")
        # lead to a pack that is gone.
        m = re.match(r'pull group (\d+)$', str(s['comment']))
        gone = [s] + ([t for t in steps if t['leg'] == s['leg'] and t['kind'] == 'move'
                       and str(t['comment']) == f'pull group {m.group(1)} approach'] if m else [])
        for t in gone:
            steps.remove(t)
    for leg in sorted({s['leg'] for s in steps}):
        renumber_leg(steps, units, leg)


# Fixes of a --from-steps plan (the Turtle-route plans), run after the exporter's own steps and before the final renumber.
FROM_STEPS_FIXES = {
    'scarlet_cathedral': fix_scarlet_cathedral,
}

# Turtle custom content this world does not have. A no-spawn entry alone is not proof (a script may summon it), so this
# list names only entries known to be Turtle-only; they leave every entry list, and a pull left with none is dropped.
TURTLE_ONLY = {
    49016: "Russell Brower, a Turtle NPC in Onyxia's Lair",
    49017: "Donnelly Dunwald, a Turtle NPC in Onyxia's Lair",
    52150: "Shadowforge Guardian, Turtle Molten Core trash (map 409 has no spawn)",
    52151: "Shadowforge Hierophant, Turtle Molten Core trash (map 409 has no spawn)",
    52152: "Turtle Molten Core trash (no creature template in this world)",
    62500: "a Turtle Farraki arena mob (map 209 has no spawn)",
}

# The same creature under another id in this world (the Turtle route names the Turtle id).
ENTRY_REMAP = {
    'zul_gurub': {14599: 14509},   # High Priest Thekal
}

# Legs of the Turtle route that are all Turtle custom content: their waypoints lead through rooms this world's spawns
# do not fill, so the leg goes whole rather than leaving a walk nobody needs.
DROP_LEGS = {
    'zulfarrak': {'farraki_arena', 'zeljeb'},
}

# Columns of the ForeverCore-only unit table (the exporter's schema), for a source export that carries no unit rows.
STEP_UNIT_COLS = ('plan', 'leg', 'seq', 'idx', 'entry', 'x', 'y', 'z', 'role', 'comment')


def read_objects(mp):
    """{entry: [(x, y, z)]} of the map's gameobject spawns, from the same TSV as read_spawns (kind 'object')."""
    objects = defaultdict(list)
    with open(os.path.join(DATA, f'spawns-map{mp}.tsv')) as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            g, e, x, y, z, _mt, kind, _path = line.rstrip('\n').split('\t')
            if kind == 'object':
                objects[int(e)].append((float(x), float(y), float(z)))
    return objects


def apply_remap(plan, steps, units, log):
    """The plan's Turtle ids to this world's: ENTRY_REMAP entries, and Turtle-only entries dropped from every list."""
    remap = ENTRY_REMAP.get(plan['plan'], {})
    for s in steps:
        if s['entry'] in remap:
            log.append(f"  entry {s['entry']} -> {remap[s['entry']]} leg {s['leg']} seq {s['seq']} ({s['kind']})")
            s['entry'] = remap[s['entry']]
        if s['entries']:
            es = [int(e) for e in str(s['entries']).split(',') if e.strip()]
            known = [e for e in es if e not in TURTLE_ONLY]
            if known != es:
                for e in es:
                    if e in TURTLE_ONLY:
                        log.append(f"  dropped entry {e} from leg {s['leg']} seq {s['seq']} ({s['kind']}): {TURTLE_ONLY[e]}")
                s['entries'] = ','.join(str(e) for e in known)
    for u in units:
        u['entry'] = remap.get(u['entry'], u['entry'])
    for key in ('cc_priority', 'cc_always', 'kill_first'):
        if plan.get(key):
            es = [int(e) for e in str(plan[key]).split(',') if e.strip()]
            plan[key] = ','.join(str(e) for e in (remap.get(e, e) for e in es) if e not in TURTLE_ONLY)


def entries_of(step):
    """The step's `entries` column as the integers it lists (the SQL parser keeps it as text)."""
    return [int(e) for e in str(step.get('entries', '')).split(',') if e.strip()]


def step_distance(step, spawn, paths):
    """The 3D distance from a step's point to a spawn, or to the nearest node of the patroller's own path."""
    d = math.dist((step['x'], step['y'], step['z']), (spawn['x'], spawn['y'], spawn['z']))
    for node in paths.get(spawn['path'], []):
        d = min(d, math.dist((step['x'], step['y'], step['z']), node))
    return d


def synth_units(plan, steps, spawns, paths, log):
    """The unit rows of a source export that carries none (a Turtle-route export): one row per pack member at its spawn.

    A pull takes the free spawns of its entries nearest its point (a patroller through its own waypoint path as well),
    nearest pairs first across the plan, so one spawn serves one step; its radius grows to cover what it took. A boss
    takes its boss entry (role boss) and each of its `first` entries (role first). A pull whose entries have no spawn
    anywhere (a script summons the pack, e.g. Zul'Farrak's Shallow Graves) stays with no unit row; a pull whose entries
    do have spawns but none this close is dropped with the reason.
    """
    by_entry = defaultdict(list)
    for s in spawns:
        by_entry[s['entry']].append(s)
    used = set()
    units = []

    def unit(step, spawn, entry, role):
        return dict(plan=plan['plan'], leg=step['leg'], seq=step['seq'], idx=0, entry=entry, x=spawn['x'],
                    y=spawn['y'], z=spawn['z'], role=role, comment='')

    ordered = sorted(steps, key=lambda s: (s['leg'], s['seq']))
    for st in ordered:
        if st['kind'] != 'boss':
            continue
        free = [s for s in by_entry.get(st['entry'], []) if s['guid'] not in used]
        if free:
            spawn = min(free, key=lambda s: d3(st, s))
            if d3(st, spawn) <= 60:
                used.add(spawn['guid'])
                units.append(unit(st, spawn, st['entry'], 'boss'))
                if d3(st, spawn) > 3:
                    log.append(f"  boss {st['entry']} leg {st['leg']} seq {st['seq']}: point {d3(st, spawn):.1f} yd to its spawn")
                st['x'], st['y'], st['z'] = spawn['x'], spawn['y'], spawn['z']
        for entry in entries_of(st):
            free = [s for s in by_entry.get(entry, []) if s['guid'] not in used]
            if not free:
                continue
            spawn = min(free, key=lambda s: d3(st, s))
            if d3(st, spawn) <= max(float(st['radius']), 30):
                used.add(spawn['guid'])
                units.append(unit(st, spawn, entry, 'first'))

    pulls = [st for st in ordered if st['kind'] == 'pull']

    def match(i, limit):
        st = pulls[i]
        out = []
        for entry in entries_of(st):
            for spawn in by_entry.get(entry, []):
                if spawn['guid'] in used:
                    continue
                d = step_distance(st, spawn, paths)
                if d <= limit:
                    out.append((round(d, 4), spawn['guid'], entry, spawn))
        out.sort(key=lambda p: (p[0], p[1]))
        return out

    pairs = [(d, i, guid, entry, spawn)
             for i in range(len(pulls))
             for d, guid, entry, spawn in match(i, min(max(float(pulls[i]['radius']), 8) + 6, 30))]
    pairs.sort(key=lambda p: (p[0], p[1], p[2]))
    got = defaultdict(list)
    for d, i, guid, entry, spawn in pairs:
        if guid in used:
            continue
        used.add(guid)
        got[i].append((d, entry, spawn))
    # a pull whose pack stands farther than that (the Turtle route's point and this world's spawns differ) is re-centred
    # on the nearest free spawn of its entries, within 40 yd, rather than widening the radius over the next pack
    for i, st in enumerate(pulls):
        if i in got:
            continue
        free = [s for e in entries_of(st) for s in by_entry.get(e, []) if s['guid'] not in used]
        if not free:
            continue
        anchor = min(free, key=lambda s: step_distance(st, s, paths))
        apart = step_distance(st, anchor, paths)
        if apart > 40:
            continue
        log.append(f"  pull leg {st['leg']} seq {st['seq']}: re-centred {apart:.1f} yd on the spawn of {anchor['entry']}")
        st['x'], st['y'], st['z'] = anchor['x'], anchor['y'], anchor['z']
        for _d, guid, entry, spawn in match(i, 12):
            if guid in used:
                continue
            used.add(guid)
            got[i].append((step_distance(st, spawn, paths), entry, spawn))
    for i, st in enumerate(pulls):
        if i not in got:
            continue
        farthest = max(d for d, _e, _s in got[i])
        st['radius'] = max(float(st['radius']), min(30.0, math.ceil((farthest + 0.5) * 10) / 10))
        for d, entry, spawn in got[i]:
            role = 'patrol' if spawn['move'] == 2 or spawn['path'] else 'pack'
            units.append(unit(st, spawn, entry, role))
    for i, st in enumerate(pulls):
        if i in got:
            continue
        entries = entries_of(st)
        missing = [e for e in entries if not by_entry.get(e)]
        if missing and len(missing) == len(entries):
            log.append(f"  pull leg {st['leg']} seq {st['seq']}: entries {','.join(str(e) for e in entries)} "
                       f"have no spawn on this map (a script summons them): no unit rows")
            continue
        log.append(f"  dropped pull leg {st['leg']} seq {st['seq']} at {st['x']:.1f} {st['y']:.1f} {st['z']:.1f} "
                   f"({st['entries']}): no free spawn of {','.join(str(e) for e in entries)} within reach")
        steps.remove(st)
    return units, used


def snap_object_points(steps, objects, spawns, log):
    """The object steps take this world's object position: the nearest spawn of their entry (a corpse entry through the
    map's creature spawns). A script-made object with no spawn stays where the route put it."""
    by_entry = defaultdict(list)
    for s in spawns:
        by_entry[s['entry']].append((s['x'], s['y'], s['z']))
    for st in steps:
        if st['kind'] not in ('open', 'open_proof', 'use_on', 'wait_object', 'ritual', 'loot') or not st['entry']:
            continue
        candidates = objects.get(st['entry']) or by_entry.get(st['entry']) or []
        if not candidates:
            log.append(f"  object {st['entry']} leg {st['leg']} seq {st['seq']} ({st['kind']}): no spawn on this map "
                       f"(made by a script); the point stays")
            continue
        best = min(candidates, key=lambda p: math.dist((st['x'], st['y'], st['z']), p))
        d = math.dist((st['x'], st['y'], st['z']), best)
        if d > 1.5:
            if d > 60:
                log.append(f"  object {st['entry']} leg {st['leg']} seq {st['seq']} ({st['kind']}): nearest spawn "
                           f"{d:.1f} yd away, the point stays")
                continue
            log.append(f"  object {st['entry']} leg {st['leg']} seq {st['seq']} ({st['kind']}): point moved {d:.1f} yd "
                       f"to its spawn")
            st['x'], st['y'], st['z'] = best


def drop_orphan_approaches(steps, log):
    """A pull's `--approach-hops` moves go with the pull: a move to "pull group N approach" whose pull group is not in
    its leg any more (the pack was Turtle-only) would walk the party to an empty spot."""
    groups = defaultdict(set)
    for s in steps:
        if s['kind'] == 'pull':
            m = re.match(r'pull group (\d+)', str(s['comment']))
            if m:
                groups[s['leg']].add(m.group(1))
    for s in list(steps):
        m = re.match(r'pull group (\d+) approach$', str(s['comment'])) if s['kind'] == 'move' else None
        if m and m.group(1) not in groups[s['leg']]:
            log.append(f"  dropped approach move leg {s['leg']} seq {s['seq']}: its pull group {m.group(1)} is gone")
            steps.remove(s)


def prune_legs(steps, units, legs, original_nonmove, log):
    """A leg that had pulls, bosses or events and has none left was all Turtle custom content: it goes whole, and the
    later legs close up. A leg that was only moves stays (a corridor)."""
    have = {s['leg'] for s in steps}
    nonmove = {s['leg'] for s in steps if s['kind'] not in ('move', 'move_direct', 'move_hop_exact')}
    names = {l['leg']: l['name'] for l in legs}
    for leg in sorted(set(original_nonmove) - nonmove):
        log.append(f"  dropped leg {leg} ({names.get(leg, '?')}): every pull, boss and event row in it was Turtle-only")
    remap = {leg: n for n, leg in enumerate(sorted(have))}
    for s in steps:
        s['leg'] = remap[s['leg']]
    for u in units:
        u['leg'] = remap[u['leg']]
    kept = [dict(l, leg=remap[l['leg']]) for l in legs if l['leg'] in remap]
    return kept, steps, units


def renumber(steps, units):
    for leg in sorted({s['leg'] for s in steps}):
        ls = sorted([s for s in steps if s['leg'] == leg], key=lambda s: s['seq'])
        seq = {s['seq']: n for n, s in enumerate(ls)}
        for s in ls:
            s['seq'] = seq[s['seq']]
        for u in units:
            if u['leg'] == leg:
                u['seq'] = seq[u['seq']]
    units.sort(key=lambda u: (u['leg'], u['seq'], u['idx']))
    n = defaultdict(int)
    for u in units:
        u['idx'] = n[(u['leg'], u['seq'])]
        n[(u['leg'], u['seq'])] += 1
    steps.sort(key=lambda s: (s['leg'], s['seq']))

# ------------------------------------------------------------------------------------------------------------- writing

def sql_val(v):
    if isinstance(v, str):
        return "'" + v.replace("'", "''") + "'"
    if isinstance(v, float):
        return f'{v:.3f}'
    return str(v)


# The plan tables' text columns (forever/sql/world/2026_11_20_00_tortoisebots_plans.sql): a longer text makes the
# live updater refuse the file (MySQL error 1406), so the writer clamps it.
WIDTHS = {
    ('ai_dungeon_plan', 'plan'): 32, ('ai_dungeon_plan', 'source'): 64, ('ai_dungeon_plan', 'comment'): 255,
    ('ai_dungeon_leg', 'name'): 32, ('ai_dungeon_leg', 'comment'): 255,
    ('ai_dungeon_step', 'kind'): 16, ('ai_dungeon_step', 'entries'): 255, ('ai_dungeon_step', 'comment'): 255,
    ('ai_dungeon_step_unit', 'role'): 8, ('ai_dungeon_step_unit', 'comment'): 255,
    ('ai_dungeon_leg_need', 'name'): 64, ('ai_dungeon_leg_need', 'how'): 255, ('ai_dungeon_leg_need', 'comment'): 255,
    ('ai_dungeon_boss', 'name'): 64,
}


def write(path, header, plan, P, steps, units):
    from high_plan_events import apply
    apply(plan, P, steps, units, read_spawns, read_objects)
    from uldaman_plan_events import apply as apply_uldaman_events
    if plan['plan'] == 'uldaman':
        apply_uldaman_events(plan, P, steps, units)
        renumber(steps, units)
    name = plan['plan']
    L = []
    L += header
    L.append(f"-- {name}: map {plan['map']}, {len(P['ai_dungeon_leg'][1])} legs, {len(steps)} steps, "
             f"{sum(1 for s in steps if s['kind'] == 'pull')} pull groups, {len(units)} unit rows")
    L.append('START TRANSACTION;')
    for t in ('ai_dungeon_step_unit', 'ai_dungeon_leg_need', 'ai_dungeon_step', 'ai_dungeon_leg', 'ai_dungeon_plan'):
        if t in P or t in ('ai_dungeon_step_unit', 'ai_dungeon_step', 'ai_dungeon_leg', 'ai_dungeon_plan'):
            L.append(f"DELETE FROM `{t}` WHERE `plan` = '{name}';")
    for t, rows in (('ai_dungeon_plan', [plan]), ('ai_dungeon_leg', P['ai_dungeon_leg'][1]),
                    ('ai_dungeon_leg_need', P.get('ai_dungeon_leg_need', (None, []))[1]),
                    ('ai_dungeon_step', steps), ('ai_dungeon_step_unit', units)):
        if not rows:
            continue
        cols = list(P[t][0])
        # A gossip row's door is a column the older exports do not carry; the writer adds it when a plan sets one.
        if t == 'ai_dungeon_step' and 'door' not in cols and any('door' in r for r in rows):
            cols.append('door')
        for r in rows:
            for c in cols:
                w = WIDTHS.get((t, c))
                if c in r and w is not None and isinstance(r[c], str) and len(r[c]) > w:
                    r[c] = r[c][:w]
        L.append(f"INSERT INTO `{t}` (" + ', '.join(f'`{c}`' for c in cols) + ') VALUES')
        L.append(',\n'.join('(' + ', '.join(sql_val(r[c]) if c in r else '0' for c in cols) + ')' for r in rows) + ';')
    if 'ai_dungeon_boss' in P:
        cols, rows = P['ai_dungeon_boss']
        # A plan whose every boss step went (a boss this world cannot fight) has no row of its own to write.
        if rows:
            for r in rows:
                for c in cols:
                    w = WIDTHS.get(('ai_dungeon_boss', c))
                    if w is not None and isinstance(r[c], str) and len(r[c]) > w:
                        r[c] = r[c][:w]
            L.append(f"INSERT INTO `ai_dungeon_boss` (" + ', '.join(f'`{c}`' for c in cols) + ') VALUES')
            L.append(',\n'.join('(' + ', '.join(sql_val(r[c]) for c in cols) + ')' for r in rows))
            L.append("ON DUPLICATE KEY UPDATE `name` = IF(VALUES(`name`) <> '', VALUES(`name`), `name`);")
    L.append('COMMIT;')
    with open(path, 'w') as f:
        f.write('\n'.join(L) + '\n')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--sql', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--plan', default='', help='the plan of a migration that carries several (default: the file holds one)')
    ap.add_argument('--source', default='', help='the plan row source text (at most 64 characters)')
    ap.add_argument('--applied-input', action='store_true',
                    help='the --sql file is an applied migration (already carries PLAN_FIXES): apply only LATER_FIXES')
    ap.add_argument('--from-steps', action='store_true',
                    help='the export has no ai_dungeon_step_unit rows (a Turtle route): make them from this map\'s '
                         'spawns, take out the Turtle-only entries and legs, and put the object steps on their spawns')
    ap.add_argument('--boss-names', default='', help='a TSV of map, entry, name for the ai_dungeon_boss rows')
    a = ap.parse_args()
    text = open(a.sql).read()
    P = parse_sql(text)
    if a.plan:
        for t in ('ai_dungeon_plan', 'ai_dungeon_leg', 'ai_dungeon_step', 'ai_dungeon_step_unit', 'ai_dungeon_leg_need'):
            if t in P:
                P[t] = (P[t][0], [r for r in P[t][1] if r.get('plan') == a.plan])
        if not P['ai_dungeon_plan'][1]:
            raise SystemExit(f"{a.plan}: no ai_dungeon_plan row in {a.sql}")
    plan = dict(P['ai_dungeon_plan'][1][0])
    if a.applied_input and plan['plan'] not in APPLIED_INPUT_PLANS:
        raise SystemExit(f"--applied-input is only for {sorted(APPLIED_INPUT_PLANS)}; {plan['plan']} keeps its applied rows")
    if a.source:
        plan['source'] = a.source[:64]
    steps = [dict(s) for s in P['ai_dungeon_step'][1]]
    units = [dict(u) for u in P['ai_dungeon_step_unit'][1]] if 'ai_dungeon_step_unit' in P else []
    spawns, paths = read_spawns(plan['map'])
    log = [f"{plan['plan']} (map {plan['map']}): {len(steps)} steps, {len(units)} unit rows in; {len(spawns)} creature spawns on the map"]

    if a.from_steps:
        objects = read_objects(plan['map'])
        legs = [dict(l) for l in P['ai_dungeon_leg'][1]]
        log.append(f"  from-steps: {len(objects)} object entries, {len(legs)} legs")
        apply_remap(plan, steps, units, log)
        original_nonmove = {s['leg'] for s in steps if s['kind'] not in ('move', 'move_direct', 'move_hop_exact')}
        drop = DROP_LEGS.get(plan['plan'], set())
        for l in legs:
            if l['name'] in drop:
                log.append(f"  dropped leg {l['leg']} ({l['name']}): a Turtle custom leg")
                steps = [s for s in steps if s['leg'] != l['leg']]
        original_nonmove = {leg for leg in original_nonmove if leg not in {l['leg'] for l in legs if l['name'] in drop}}
        spawned = {s['entry'] for s in spawns}
        for s in list(steps):
            if s['kind'] == 'boss' and s['entry'] in UNFIGHTABLE_BOSSES:
                log.append(f"  dropped boss step leg {s['leg']} seq {s['seq']}: boss {s['entry']} cannot be fought in "
                           f"this world: {UNFIGHTABLE_BOSSES[s['entry']]}")
                steps.remove(s)
            elif s['kind'] == 'boss' and s['entry'] not in spawned:
                if s['entry'] in EVENT_BOSSES:
                    log.append(f"  kept boss step leg {s['leg']} seq {s['seq']}: {s['entry']} has no spawn row: {EVENT_BOSSES[s['entry']]}")
                else:
                    log.append(f"  dropped boss step leg {s['leg']} seq {s['seq']}: boss {s['entry']} has no spawn on this map (a Turtle-only boss)")
                    steps.remove(s)
        units, _used = synth_units(plan, steps, spawns, paths, log)
        drop_orphan_approaches(steps, log)
        snap_object_points(steps, objects, spawns, log)
        legs, steps, units = prune_legs(steps, units, legs, original_nonmove, log)
        renumber(steps, units)
        fix = FROM_STEPS_FIXES.get(plan['plan'])
        if fix:
            fix(steps, units, log)
            renumber(steps, units)
        names = {}
        if a.boss_names:
            with open(a.boss_names) as f:
                for line in f:
                    if line.startswith('#') or not line.strip():
                        continue
                    m, e, name = line.rstrip('\n').split('\t', 2)
                    names[(int(m), int(e))] = name
        boss_rows = []
        seen = set()
        for s in steps:
            if s['kind'] == 'boss' and s['entry'] and s['entry'] not in seen:
                seen.add(s['entry'])
                boss_rows.append(dict(map=plan['map'], entry=s['entry'], name=names.get((plan['map'], s['entry']), '')))
        P['ai_dungeon_leg'] = (P['ai_dungeon_leg'][0], legs)
        P['ai_dungeon_step_unit'] = (list(STEP_UNIT_COLS), units)
        P['ai_dungeon_boss'] = (['map', 'entry', 'name'], boss_rows)
        plan['comment'] = 'plan v1, draft (re-derived for ForeverCore from the Turtle route)'
        header = [f"-- {plan['plan']} (map {plan['map']}): the Turtle-route export {os.path.basename(a.sql)} re-derived for",
                  "-- ForeverCore by forever/tools/plan_rows_forever.py --from-steps: every unit row stands on a spawn of",
                  f"-- this world (forever/data/plans/spawns-map{plan['map']}.tsv), the boss steps are the bosses this world has, and",
                  "-- the Turtle-only entries and legs are out. Not live-checked: treat it as a draft.",
                  "-- Tables: ai_dungeon_plan, ai_dungeon_leg, ai_dungeon_step, ai_dungeon_step_unit, ai_dungeon_boss.",
                  "-- Idempotent: one transaction per plan deletes the plan's own rows child first, then inserts them;",
                  "-- the boss table is shared by every plan on the map, so the export never deletes from it.",
                  ""]
        write(a.out, header, plan, P, steps, units)
        log.append(f"  out: {len(legs)} legs, {len(steps)} steps, {len(units)} unit rows, {len(boss_rows)} boss rows -> {a.out}")
        print('\n'.join(log), file=sys.stderr)
        return

    tbf_header = ['-- TBF #159: re-anchored to this world by forever/tools/plan_rows_forever.py from the export below: every unit row',
                  '-- stands on a spawn of the pinned world DB (forever/data/plans/spawns-map<N>.tsv); see the script for the rules.']
    header = [l for l in text.split('\n') if l.startswith('--') and not re.match(r'-- \w+: map ', l) and l not in tbf_header]
    header = header[:header.index('-- Tables: ai_dungeon_plan, ai_dungeon_leg, ai_dungeon_step, ai_dungeon_step_unit, ai_dungeon_boss.') + 1] \
        if '-- Tables: ai_dungeon_plan, ai_dungeon_leg, ai_dungeon_step, ai_dungeon_step_unit, ai_dungeon_boss.' in header else header
    header = tbf_header + header + ['']
    units, absent, used = reanchor(plan, steps, units, spawns, paths, log)
    for e, why in NEVER_KILLABLE.items():
        if any(u['entry'] == e for u in units):
            units = [u for u in units if u['entry'] != e]
            absent.add(e)
            log.append(f"  dropped the unit rows of {e}: {why}")
    # entries that are not in this world leave the steps' lists
    for s in steps:
        if s['entries']:
            es = [e for e in str(s['entries']).split(',') if e.strip()]
            keep = [e for e in es if int(e) not in absent]
            if keep != es:
                log.append(f"  leg {s['leg']} seq {s['seq']} {s['kind']}: entries {s['entries']} -> {','.join(keep) or '(none)'}")
                s['entries'] = ','.join(keep)
    # a boss step for a boss with no spawn on this map: an event boss stays (its script summons it), any other one is a
    # Turtle-only boss and its step goes (the leg's packs stay: they are this world's)
    spawned = {s['entry'] for s in spawns}
    for s in list(steps):
        if s['kind'] == 'boss' and s['entry'] in UNFIGHTABLE_BOSSES:
            log.append(f"  dropped boss step leg {s['leg']} seq {s['seq']}: boss {s['entry']} cannot be fought in this "
                       f"world: {UNFIGHTABLE_BOSSES[s['entry']]}")
            units = [u for u in units if (u['leg'], u['seq']) != (s['leg'], s['seq'])]
            steps.remove(s)
        elif s['kind'] == 'boss' and s['entry'] not in spawned:
            if s['entry'] in EVENT_BOSSES:
                log.append(f"  kept boss step leg {s['leg']} seq {s['seq']}: {s['entry']} has no spawn row: {EVENT_BOSSES[s['entry']]}")
            else:
                log.append(f"  dropped boss step leg {s['leg']} seq {s['seq']}: boss {s['entry']} has no spawn on this map (a Turtle-only boss)")
                units = [u for u in units if (u['leg'], u['seq']) != (s['leg'], s['seq'])]
                steps.remove(s)
    for k in ('kill_first', 'cc_priority', 'cc_always'):
        if plan.get(k):
            es = [e for e in str(plan[k]).split(',') if e.strip() and int(e) not in absent]
            plan[k] = ','.join(es)
    # pull steps with no unit row left
    have = {(u['leg'], u['seq']) for u in units}
    claimed = {u['_spawn']: (u['leg'], u['seq']) for u in units if u.get('_spawn')}

    def repull(s):
        """Its pack is in this world and every member of it is a unit row of an earlier step: a re-pull, kept."""
        ents = [int(e) for e in str(s['entries']).split(',') if e.strip()]
        reach = max(float(s['radius']), 10.0)
        mine = [sp for e in ents for sp in spawns if sp['entry'] == e
                and math.dist((sp['x'], sp['y'], sp['z']), (s['x'], s['y'], s['z'])) <= reach]
        return bool(mine) and all(claimed.get(sp['guid'], (s['leg'], s['seq'])) < (s['leg'], s['seq']) for sp in mine)

    gone = [s for s in steps if s['kind'] == 'pull' and (s['leg'], s['seq']) not in have and not repull(s)]
    for s in gone:
        log.append(f"  dropped pull step leg {s['leg']} seq {s['seq']} at {s['x']:.1f} {s['y']:.1f} {s['z']:.1f} ({s['entries']}): none of its pack is in this world")
        steps.remove(s)
        # the exporter's approach moves of that pull group (--approach-hops: comment "pull group N approach") go with it:
        # they lead to the pack's Turtle place (Deadmines live run 1 paused on one: "no walkable path toward ... -186 -533")
        m = re.match(r'pull group (\d+)$', str(s['comment']))
        if m:
            for move in [t for t in steps if t['leg'] == s['leg'] and t['kind'] == 'move'
                      and str(t['comment']) == f'pull group {m.group(1)} approach']:
                log.append(f"  dropped approach move leg {move['leg']} seq {move['seq']} at {move['x']:.1f} {move['y']:.1f} {move['z']:.1f}: its pull group {m.group(1)} is gone")
                steps.remove(move)
    # renumber
    for leg in sorted({s['leg'] for s in steps}):
        ls = sorted([s for s in steps if s['leg'] == leg], key=lambda s: s['seq'])
        remap = {s['seq']: n for n, s in enumerate(ls)}
        for s in ls:
            s['seq'] = remap[s['seq']]
        for u in units:
            if u['leg'] == leg:
                u['seq'] = remap[u['seq']]
    fix = PLAN_FIXES.get(plan['plan'])
    later = list(LATER_FIXES.get(plan['plan'], []))
    fixes = later if a.applied_input else ([fix] if fix else []) + later
    for f in fixes:
        f(steps, units, log)
    # idx again 0.. inside each step
    units.sort(key=lambda u: (u['leg'], u['seq'], u['idx']))
    n = defaultdict(int)
    for u in units:
        u['idx'] = n[(u['leg'], u['seq'])]
        n[(u['leg'], u['seq'])] += 1
    steps.sort(key=lambda s: (s['leg'], s['seq']))
    for u in units:
        u.pop('_spawn', None)
    write(a.out, header, plan, P, steps, units)
    log.append(f"  out: {len(steps)} steps, {len(units)} unit rows -> {a.out}")
    print('\n'.join(log), file=sys.stderr)


if __name__ == '__main__':
    main()
