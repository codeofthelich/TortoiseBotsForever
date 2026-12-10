#!/usr/bin/env python3
"""Refresh the spell-audit snapshot: the spells each class can learn on Forever.

    python3 forever/tools/spell_audit_extract.py --core <ForeverCore checkout> --dbc <client dbc/enUS dir> --trainers <class trainer tsv> \\
        --unbound-trainers <unbound trainer tsv> --hotfix-names <hotfix name tsv> [--out forever/data/spell-audit/class-spells.csv]

Inputs (none of them is committed):

  * `--core` a ForeverCore checkout: its tools/client_diff/wdc5.py reads the DB2 files (copy tables and all, the
    way the worldserver reads them; the lighter reader in gen_forever_rotation_spells.py misses about half of the
    SpellName rows).
  * `--dbc`  the client DB2 directory a test box serves (needs SpellName.db2 and SkillLineAbility.db2).
  * `--trainers`  `trainer_class<TAB>spell_id<TAB>req_level` lines, from a read-only select on a box's world DB:

        select distinct ct.trainer_class, ts.SpellId, ts.ReqLevel
        from trainer t join creature_trainer c on c.TrainerID = t.Id
        join creature_template ct on ct.entry = c.CreatureID join trainer_spell ts on ts.TrainerId = t.Id
        where t.Type = 0 and ct.trainer_class > 0 order by 1, 2, 3

  * `--unbound-trainers`  one spell id per line, the spells of class-type trainers that no class creature uses
    (the 1000000+ trainer ids); a spell counts for the class whose skill line carries it:

        select distinct ts.SpellId from trainer_spell ts join trainer t on t.Id = ts.TrainerId
        where t.Type = 0 and not exists (select 1 from creature_trainer c
            join creature_template ct on ct.entry = c.CreatureID
            where c.TrainerID = t.Id and ct.trainer_class > 0) order by 1

  * `--hotfix-names`  `spell_id<TAB>name` lines: the server's hotfix name rows, which add and override DB2 names
    (a hotfix-only spell such as Shank has no SpellName.db2 row):

        select ID, Name from hotfixes.spell_name where Name is not null and Name <> '' order by ID, VerifiedBuild

The talent source is the checked-in forever/data/waterys/talent-trees-70959.csv (trait-tree nodes); the spells a node
grants are the SpellRank ids of its Talent.db2 row (Talent.db2 must sit in --dbc).

Output columns: class,name,spell_ids,sources,min_level
  sources   `+`-joined, any of `named` (class `common` only: the shared-action spell exists on Forever), `trainer` (a class trainer teaches it), `line` (the class skill lines carry it, so
            the class-line pass can teach it), `talent` (a trait-tree node; spell_ids are the spells the node grants,
            empty for a Forever-only node no class-line spell matches, which resolves nothing)
  min_level lowest trainer level (empty without a trainer row)
Rows are sorted, so a refresh shows only real changes in a diff.
"""
import argparse
import csv
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))

import gen_forever_rotation_spells as db2  # noqa: E402  (CLASS_SKILL_LINES)
import spell_audit  # noqa: E402  (the shared-action spell names)

CLASS_ID = {1: 'warrior', 2: 'paladin', 3: 'hunter', 4: 'rogue', 5: 'priest', 7: 'shaman', 8: 'mage', 9: 'warlock',
            11: 'druid'}
TALENT_TREES = os.path.join(ROOT, 'forever', 'data', 'waterys', 'talent-trees-70959.csv')
DEFAULT_OUT = os.path.join(ROOT, 'forever', 'data', 'spell-audit', 'class-spells.csv')


def read_trainers(path):
    """{class name: {spell id: lowest level}}"""
    rows = {name: {} for name in CLASS_ID.values()}
    with open(path, encoding='utf-8') as handle:
        for line in handle:
            parts = line.rstrip('\n').split('\t')
            if len(parts) != 3 or not parts[0].isdigit():
                continue
            klass = CLASS_ID.get(int(parts[0]))
            if klass is None:
                continue
            spell, level = int(parts[1]), int(parts[2])
            rows[klass][spell] = min(level, rows[klass].get(spell, level))
    return rows


def read_ids(path):
    with open(path, encoding='utf-8') as handle:
        return {int(line) for line in handle if line.strip().isdigit()}


def read_hotfix_names(path):
    rows = {}
    with open(path, encoding='utf-8') as handle:
        for line in handle:
            parts = line.rstrip('\n').split('\t', 1)
            if len(parts) == 2 and parts[0].isdigit() and parts[1].strip():
                rows[int(parts[0])] = parts[1].strip().lower()
    return rows


CLASS_BIT = {'warrior': 1, 'paladin': 2, 'hunter': 4, 'rogue': 8, 'priest': 16, 'shaman': 64, 'mage': 128,
             'warlock': 256, 'druid': 1024}


def read_client(core, dbc_dir):
    """({spell id: lower-case name}, [(skill line, spell id, class mask)], {talent id: [rank spell ids]})."""
    sys.path.insert(0, os.path.join(core, 'tools', 'client_diff'))
    from wdc5 import Schemas, read_db2  # noqa: E402
    schemas = Schemas(core)
    names = {r['ID']: (r['Name'] or '').strip().lower() for r in read_db2(os.path.join(dbc_dir, 'SpellName.db2'), schemas)[0].values()}
    abilities = [(r['SkillLine'], r['Spell'], r['ClassMask'])
                 for r in read_db2(os.path.join(dbc_dir, 'SkillLineAbility.db2'), schemas)[0].values()]
    talents = {}
    for r in read_db2(os.path.join(dbc_dir, 'Talent.db2'), schemas)[0].values():
        talents[r['ID']] = [r['SpellRank%d' % i] for i in range(1, 10) if r['SpellRank%d' % i]]
    return {i: n for i, n in names.items() if n}, abilities, talents


def build(client, trainers, unbound, hotfix_names):
    id_name, abilities, talent_spells = client
    id_name = dict(id_name)
    id_name.update(hotfix_names)
    names = {}
    for spell_id, name in id_name.items():
        names.setdefault(name, []).append(spell_id)

    table = {}  # (class, spell id or name) -> [name, sources set, level]

    def add(klass, spell_id, name, source, level=''):
        key = (klass, spell_id if spell_id else 'name:' + name)
        entry = table.setdefault(key, [name, set(), ''])
        entry[1].add(source)
        if level != '' and (entry[2] == '' or level < entry[2]):
            entry[2] = level

    lines_of = {}
    for klass, lines in db2.CLASS_SKILL_LINES.items():
        for line in lines:
            lines_of[line] = klass
    by_mask = {bit: klass for klass, bit in CLASS_BIT.items()}
    # A class's ability: on one of its skill lines, or a row whose class mask names only that class.
    class_abilities = []
    class_set = set()
    for line, spell, mask in abilities:
        klass = lines_of.get(line) or by_mask.get(mask)
        if klass and spell in id_name:
            class_abilities.append((klass, spell))
            class_set.add((klass, spell))
            add(klass, spell, id_name[spell], 'line')

    for klass, spells in trainers.items():
        for spell, level in spells.items():
            if spell in id_name:
                add(klass, spell, id_name[spell], 'trainer', level)
    for klass, spell in class_abilities:
        if spell in unbound:
            add(klass, spell, id_name[spell], 'trainer')

    # The shared actions (racials, wands: strategy/actions, strategy/generic) and the pet abilities are not
    # taught to the class; their spells only have to exist. One `common` row per id carrying the name (any spell, learnable or not).
    for name, _place in spell_audit.shared_action_names()[0]:
        for spell_id in sorted(names.get(name, ())):
            add('common', spell_id, name, 'named')

    with open(TALENT_TREES, encoding='utf-8') as handle:
        reader = csv.DictReader(row for row in handle if not row.startswith('#'))
        for row in reader:
            klass = row['class']
            label = row['name'].strip().lower()
            granted = talent_spells.get(int(row['talent_id']), []) if row['talent_id'] else []
            if not granted:
                # A Forever-only node (no Talent.db2 row): only a spell of that name the class line already
                # carries counts; otherwise the label is kept without an id and resolves nothing.
                granted = [s for s in names.get(label, ()) if (klass, s) in class_set]
            if not granted:
                add(klass, 0, label, 'talent')
            for spell_id in granted:
                add(klass, spell_id, id_name.get(spell_id, label), 'talent')
    return table


def write(table, out):
    """One row per (class, name): every id of the name that way, the union of the sources, the lowest level."""
    merged = {}
    for (klass, key), (name, sources, level) in table.items():
        entry = merged.setdefault((klass, name), [set(), set(), ''])
        if isinstance(key, int):
            entry[0].add(key)
        entry[1].update(sources)
        if level != '' and (entry[2] == '' or level < entry[2]):
            entry[2] = level
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, 'w', encoding='utf-8', newline='') as handle:
        handle.write('# Spells each class can learn on Forever (client DB2 + class trainers + talent trees). '
                     'Generated by forever/tools/spell_audit_extract.py; do not edit by hand.\n')
        writer = csv.writer(handle, lineterminator='\n')
        writer.writerow(['class', 'name', 'spell_ids', 'sources', 'min_level'])
        for (klass, name), (ids, sources, level) in sorted(merged.items()):
            writer.writerow([klass, name, ';'.join(str(i) for i in sorted(ids)), '+'.join(sorted(sources)), level])
    return len(merged)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--core', required=True)
    parser.add_argument('--dbc', required=True)
    parser.add_argument('--trainers', required=True)
    parser.add_argument('--unbound-trainers', required=True)
    parser.add_argument('--hotfix-names', required=True)
    parser.add_argument('--out', default=DEFAULT_OUT)
    args = parser.parse_args(argv[1:])
    table = build(read_client(args.core, args.dbc), read_trainers(args.trainers), read_ids(args.unbound_trainers),
                  read_hotfix_names(args.hotfix_names))
    print('wrote %d rows to %s' % (write(table, args.out), args.out))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
