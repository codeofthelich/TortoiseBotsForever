#!/usr/bin/env python3
"""Static spell audit: does every spell name an action casts resolve on Forever, for the class that casts it?

An action whose spell name matches no spell makes SpellIdValue return 0 (ChatHelper::SpellIds is an exact,
lower-cased name match), so the action is skipped and nothing is logged. This tool finds those names without a
server, from the checked-in snapshot forever/data/spell-audit/class-spells.csv (refresh it with
forever/tools/spell_audit_extract.py).

    python3 tools/spell_audit.py                 report UNKNOWN and UNUSED per class (exit 1 on a new UNKNOWN)
    python3 tools/spell_audit.py --class paladin one class
    python3 tools/spell_audit.py --all           UNUSED also lists line-only and talent-only names
    python3 tools/spell_audit.py --markdown      the report as a markdown block (for a PR body)

What it reads: ai/playerbot/strategy/<class>/*Actions.{h,cpp}. A spell name is the string literal an action hands
to a spell-casting base class (CastSpellAction, CastBuffSpellAction, BuffOnPartyAction, ...) or to an *_ACTION
macro from AiObject.h, or names directly in `CastSpell("...")` / `CanCastSpell("...")` anywhere in the class's strategy sources
(an action's Execute, a pull strategy's fallback);
`inline std::string F() { return "name"; }` helpers in the same file are followed. The
shared actions (strategy/actions and strategy/generic: racials, wands, ...) resolve against any class.

  UNKNOWN  a name no spell of that class carries (not on the class's trainer, class skill lines or talent trees).
           Fails the run unless forever/data/spell-audit/allow.csv lists it with a reason.
  UNUSED   a spell the class can learn that no action of the class casts. A report only; names whose literal
           still appears elsewhere in the class's strategy code are marked `*`.
  STALE    an allow.csv row that is no longer needed (the name resolves, or no action uses it). Fails the run so
           the list cannot rot.
  Not seen: spell names built from non-literals and names outside action and cast-site code. A literal pushed onto a
           `...Spells` runtime list (`polySpells.push_back("polymorph: turtle")`) is seen; DYNAMIC lists the
           constructor arguments that are not literals.
  UNCLASSIFIED / DYNAMIC  a constructor base this tool has no rule for, or a spell argument that is not a literal.
           UNCLASSIFIED fails the run (add the base to SPELL_BASES or NOT_SPELL_BASES); DYNAMIC is reported only.
"""
import argparse
import csv
import os
import re
import sys
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STRATEGY = os.path.join(ROOT, 'ai', 'playerbot', 'strategy')
SNAPSHOT = os.path.join(ROOT, 'forever', 'data', 'spell-audit', 'class-spells.csv')
ALLOW = os.path.join(ROOT, 'forever', 'data', 'spell-audit', 'allow.csv')

CLASSES = ['warrior', 'paladin', 'hunter', 'rogue', 'priest', 'shaman', 'mage', 'warlock', 'druid']
SHARED_DIRS = ['actions', 'generic']

# Constructor bases whose first string argument is a spell name (besides every Cast*SpellAction-style base that
# SPELL_BASE_PATTERN matches).
# Pet abilities are not taught to the class: the spell only has to exist (the snapshot's `common` rows).
PET_BASES = {'CastPetSpellAction'}
SPELL_BASES = PET_BASES | {
    'BuffOnPartyAction', 'BuffOnTankAction', 'GreaterBuffOnPartyAction', 'HealPartyMemberAction',
    'HealHotPartyMemberAction', 'CurePartyMemberAction', 'ResurrectPartyMemberAction', 'TrapOnTargetAction',
    'TrapInPlace', 'TrapOnCcTargetAction', 'HunterMeleeRowAction', 'CastAuraSpellAction',
}
SPELL_BASE_PATTERN = re.compile(r'^Cast\w*Action$')
# Bases with a string first argument that is not a spell name (an action key, an item, an aura to strip, ...).
NOT_SPELL_BASES = {
    'Action', 'MovementAction', 'AttackAction', 'UpdateStrategyDependenciesAction', 'RpgSubAction', 'Trigger',
    'Multiplier', 'ReturnPositionResetAction', 'ReachTargetAction', 'SetSpellTargetAction', 'PullRequestAction',
    'PullEndAction', 'TrapOnCcTargetActionBase', 'UseItemIdAction', 'ApplyPoisonAction', 'RemoveAuraAction',
    'ChooseTravelTargetAction', 'ChatCommandAction', 'ChangeCombatStrategyAction', 'ChangeAllStrategyAction',
    'CalculatedValue', 'UnitCalculatedValue', 'MoveAwayFromHazard', 'FollowAction', 'PetitionOfferAction',
    'StayActionBase', 'Strategy', 'CastItemTargetAction', 'CastSpellTargetAction', 'CastCustomSpellAction',
    'CastWarriorGapCloserAction',
}
# Macros from AiObject.h: the number of the argument that is a spell (0 = the class name), plus extra spell args.
MACRO_SPELL_ARGS = {
    'MELEE_ACTION': [1], 'MELEE_ACTION_U': [1], 'SPELL_ACTION': [1], 'SPELL_ACTION_U': [1],
    'MELEE_INTERRUPT_ACTION': [1], 'INTERRUPT_SPELL_ACTION': [1], 'HEAL_ACTION': [1], 'HEAL_ACTION_U': [1],
    'HEAL_PARTY_ACTION_E': [1], 'HEAL_HOT_PARTY_ACTION_E': [1], 'AOE_HEAL_ACTION': [1],
    'REMOVE_BUFF_ACTION': [], 'BUFF_ACTION': [1], 'BUFF_ACTION_U': [1], 'BUFF_PARTY_ACTION': [1],
    'GREATER_BUFF_PARTY_ACTION': [1, 2], 'CURE_ACTION': [1], 'CURE_PARTY_ACTION': [1], 'RESS_ACTION': [1],
    'MELEE_DEBUFF_ACTION': [1], 'RANGED_DEBUFF_ACTION': [1], 'MELEE_DEBUFF_ACTION_U': [1],
    'RANGED_DEBUFF_ACTION_U': [1], 'MELEE_DEBUFF_ACTION_R': [1], 'RANGED_DEBUFF_ACTION_R': [1],
    'MELEE_DEBUFF_ENEMY_ACTION': [1], 'RANGED_DEBUFF_ENEMY_ACTION': [1], 'REACH_ACTION': [], 'REACH_ACTION_U': [],
    'ENEMY_HEALER_ACTION': [1], 'SNARE_ACTION': [1], 'CC_ACTION': [1], 'PROTECT_ACTION': [1],
    'BEGIN_SPELL_ACTION': [1], 'BEGIN_INTERRUPT_SPELL_ACTION': [1], 'BEGIN_MELEE_DEBUFF_ACTION': [1],
    'BEGIN_RANGED_DEBUFF_ACTION': [1], 'BEGIN_RANGED_SPELL_ACTION': [1], 'BEGIN_MELEE_SPELL_ACTION': [1],
    'BEGIN_BUFF_ON_PARTY_ACTION': [1],
}
# GREATER_BUFF_PARTY_ACTION / GreaterBuffOnPartyAction carry the lower-rank spell as a further string argument.
EXTRA_SPELL_ARG_BASES = {'GreaterBuffOnPartyAction': [3]}


def strip_comments(text):
    """Remove // and /* */ comments, keeping string literals and the line count."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == '\\' else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif c == "'":
            j = i + 1
            while j < n and text[j] != "'":
                j += 2 if text[j] == '\\' else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith('//', i):
            j = text.find('\n', i)
            i = n if j < 0 else j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append('\n' * text.count('\n', i, j))
            i = j
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def split_call(text, open_index):
    """Arguments of the call whose '(' sits at open_index: ([argument text], index after the ')')."""
    args, depth, start, i, n = [], 0, open_index + 1, open_index, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            i += 1
            while i < n and text[i] != '"':
                i += 2 if text[i] == '\\' else 1
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
            if depth == 0:
                args.append(text[start:i].strip())
                return args, i + 1
        elif c == ',' and depth == 1:
            args.append(text[start:i].strip())
            start = i + 1
        i += 1
    return args, n


LITERAL = re.compile(r'^"((?:[^"\\]|\\.)*)"$')
HELPER_CALL = re.compile(r'^(\w+)\(\)$')
HELPER_DEF = re.compile(r'(?:inline|static|constexpr)\s+(?:const\s+)?(?:std::string|char\s*const\s*\*|const\s+char\s*\*)\s+(\w+)\s*\(\s*\)\s*'
                        r'\{\s*return\s+"((?:[^"\\]|\\.)*)"\s*;\s*\}')
# A spell named at the cast site itself (`ai->CastSpell("vanish", bot)`), apart from the action's constructor name.
DIRECT_CAST = re.compile(r'\b(?:CastSpell|CanCastSpell)\s*\(\s*("(?:[^"\\]|\\.)*")')
# A literal pushed onto a runtime spell list (`polySpells.push_back("polymorph: turtle")`).
RUNTIME_LIST = re.compile(r'\b\w*Spells\s*\.\s*push_back\s*\(\s*("(?:[^"\\]|\\.)*")')
CTOR = re.compile(r':\s*(\w+)\s*\(\s*ai\s*,')
MACRO = re.compile(r'\b(' + '|'.join(sorted(MACRO_SPELL_ARGS, key=len, reverse=True)) + r')\s*\(')


def line_of(text, index):
    return text.count('\n', 0, index) + 1


def action_names(path, rel):
    """([(spell name, 'file:line')], [(problem kind, detail)]) for one source file."""
    with open(path, encoding='utf-8', errors='replace') as handle:
        return action_names_from_text(handle.read(), rel)


def action_names_from_text(text, rel):
    """action_names over source text already in memory (forever/tools/spec_audit.py reuses it)."""
    text = strip_comments(text)
    helpers = {name: value for name, value in HELPER_DEF.findall(text)}
    found, problems = [], []

    def take(arg, index, what):
        place = '%s:%d' % (rel, line_of(text, index))
        if what in PET_BASES:
            place = 'pet:' + place
        match = LITERAL.match(arg)
        if match:
            found.append((match.group(1).lower(), place))
            return
        call = HELPER_CALL.match(arg)
        if call and call.group(1) in helpers:
            found.append((helpers[call.group(1)].lower(), place))
            return
        problems.append(('DYNAMIC', '%s %s(%s)' % (place, what, arg)))

    for match in MACRO.finditer(text):
        macro = match.group(1)
        if text[:match.start()].rstrip().endswith('#define'):
            continue
        args, _end = split_call(text, match.end() - 1)
        for position in MACRO_SPELL_ARGS[macro]:
            if position < len(args):
                take(args[position], match.start(), macro)

    for match in DIRECT_CAST.finditer(text):
        take(match.group(1), match.start(), 'CastSpell')

    for match in RUNTIME_LIST.finditer(text):
        take(match.group(1), match.start(), 'runtime list')

    for match in CTOR.finditer(text):
        base = match.group(1)
        args, _end = split_call(text, text.index('(', match.start() + 1))
        first = args[1] if len(args) > 1 else ''
        if base in SPELL_BASES or (SPELL_BASE_PATTERN.match(base) and base not in NOT_SPELL_BASES):
            if first and not LITERAL.match(first) and not HELPER_CALL.match(first) and re.match(r'^[a-z]\w*$', first):
                continue  # a forwarding constructor argument (`std::string spell`), not a name
            take(first, match.start(), base)
            for position in EXTRA_SPELL_ARG_BASES.get(base, []):
                if position < len(args) and LITERAL.match(args[position]):
                    take(args[position], match.start(), base)
        elif 'Action' in base and base not in NOT_SPELL_BASES and LITERAL.match(first):
            problems.append(('UNCLASSIFIED', '%s %s(ai, %s)' % (rel + ':%d' % line_of(text, match.start()), base, first)))
    return found, problems


def source_files(directory):
    base = os.path.join(STRATEGY, directory)
    if not os.path.isdir(base):
        return []
    return sorted(os.path.join(base, f) for f in os.listdir(base) if re.search(r'Actions\.(h|cpp)$', f))


def strategy_sources(directory):
    """Every .h/.cpp of a class directory (strategies and triggers too), for the direct cast sites."""
    base = os.path.join(STRATEGY, directory)
    if not os.path.isdir(base):
        return []
    return sorted(os.path.join(base, f) for f in os.listdir(base) if f.endswith(('.h', '.cpp')))


def direct_cast_names(path, rel):
    with open(path, encoding='utf-8', errors='replace') as handle:
        return direct_cast_names_from_text(handle.read(), rel)


def direct_cast_names_from_text(text, rel):
    """direct_cast_names over source text already in memory (forever/tools/spec_audit.py reuses it)."""
    text = strip_comments(text)
    return [(m.group(1)[1:-1].lower(), '%s:%d' % (rel, line_of(text, m.start()))) for m in DIRECT_CAST.finditer(text)]


def all_literals(directory):
    """Every lower-cased string literal of the directory's strategy sources (triggers, strategies, actions)."""
    base = os.path.join(STRATEGY, directory)
    out = set()
    for name in sorted(os.listdir(base)):
        if not name.endswith(('.h', '.cpp')):
            continue
        with open(os.path.join(base, name), encoding='utf-8', errors='replace') as handle:
            for literal in re.findall(r'"((?:[^"\\\n]|\\.)*)"', strip_comments(handle.read())):
                out.add(literal.lower())
    return out


def load_snapshot(path=SNAPSHOT):
    """{class: {name: {'ids': [..], 'sources': set, 'level': int or None}}}"""
    table = defaultdict(dict)
    with open(path, encoding='utf-8', newline='') as handle:
        rows = csv.DictReader(line for line in handle if not line.startswith('#'))
        for row in rows:
            ids = [int(i) for i in row['spell_ids'].split(';') if i]
            if not ids:
                continue  # a talent label with no spell of that name: nothing a bot can cast
            entry = table[row['class']].setdefault(row['name'], {'ids': [], 'sources': set(), 'level': None})
            entry['ids'].extend(ids)
            entry['sources'].update(row['sources'].split('+'))
            if row['min_level']:
                level = int(row['min_level'])
                entry['level'] = level if entry['level'] is None else min(entry['level'], level)
    return table


def load_allow(path=ALLOW):
    """{(class, name): reason}; class `*` means every class."""
    allow = {}
    if not os.path.exists(path):
        return allow
    with open(path, encoding='utf-8', newline='') as handle:
        for row in csv.DictReader(line for line in handle if not line.startswith('#')):
            reason = (row.get('reason') or '').strip()
            if not reason:
                raise SystemExit('%s: allow row for "%s" has no reason' % (path, row.get('name')))
            allow[(row['class'].strip(), row['name'].strip().lower())] = reason
    return allow


def shared_action_names():
    """([(name, place)], [problems]) for the names that only have to exist on Forever: the shared actions
    (strategy/actions, strategy/generic) and every class's pet abilities."""
    found, problems = [], []
    for directory in SHARED_DIRS:
        for path in source_files(directory):
            names, issues = action_names(path, os.path.relpath(path, ROOT).replace(os.sep, '/'))
            found.extend(names)
            problems.extend(issues)
    for klass in CLASSES:
        for path in source_files(klass):
            names, issues = action_names(path, os.path.relpath(path, ROOT).replace(os.sep, '/'))
            found.extend((n, p) for n, p in names if p.startswith('pet:'))
    return found, problems


def audit(only_class=None, snapshot=None, allow=None):
    snapshot = snapshot if snapshot is not None else load_snapshot()
    allow = allow if allow is not None else load_allow()
    result = {'classes': {}, 'problems': [], 'stale': []}
    used_allow = set()

    def check(klass, used, names):
        """(failing, allowed) for the used names {name: [places]} against a class's name table."""
        failing, allowed = {}, {}
        for name, places in sorted(used.items()):
            if name in names:
                continue
            key = (klass, name) if (klass, name) in allow else ('*', name)
            if key in allow:
                allowed[name] = (places, allow[key])
                used_allow.add(key)
            else:
                failing[name] = places
        return failing, allowed

    # Shared actions (racials, wands, ...): the spell must exist on Forever; the snapshot's `common` rows hold the
    # names of those spells.
    shared, problems = shared_action_names()
    result['problems'].extend(problems)
    shared_used = defaultdict(list)
    for name, place in shared:
        shared_used[name].append(place[4:] if place.startswith('pet:') else place)
    if not only_class:
        failing, allowed = check('common', shared_used, snapshot.get('common', {}))
        result['classes']['common'] = {'actions': len(shared_used), 'unknown': failing, 'allowed': allowed, 'unused': {}}

    for klass in CLASSES:
        if only_class and klass != only_class:
            continue
        names = snapshot.get(klass, {})
        used = defaultdict(list)
        action_files = set(source_files(klass))
        for path in source_files(klass):
            found, problems = action_names(path, os.path.relpath(path, ROOT).replace(os.sep, '/'))
            for name, place in found:
                used[name].append(place)
            result['problems'].extend(problems)
        # Spells named at a cast site anywhere in the class's strategy code (the Growl fallback of a pull strategy).
        for path in strategy_sources(klass):
            if path in action_files:
                continue
            for name, place in direct_cast_names(path, os.path.relpath(path, ROOT).replace(os.sep, '/')):
                used[name].append(place)

        pets = {n: p for n, p in used.items() if all(x.startswith('pet:') for x in p)}
        used = {n: p for n, p in used.items() if n not in pets}
        failing, allowed = check(klass, used, names)
        referenced = all_literals(klass)
        unused = {}
        for name, entry in names.items():
            if name not in used and name not in shared_used:
                unused[name] = dict(entry, referenced=name in referenced)
        result['classes'][klass] = {'actions': len(used) + len(pets), 'unknown': failing, 'allowed': allowed, 'unused': unused}

    if not only_class:
        for key in sorted(allow):
            if key not in used_allow:
                result['stale'].append(key)
    return result


def unused_rows(klass_result, everything):
    rows = []
    for name, entry in sorted(klass_result['unused'].items()):
        if not everything and 'trainer' not in entry['sources']:
            continue
        rows.append((name, entry))
    return rows


def render(result, everything=False, markdown=False):
    lines = []
    fence = '```' if markdown else ''
    if fence:
        lines.append(fence)
    for klass, data in result['classes'].items():
        shown = unused_rows(data, everything)
        if klass == 'common':
            lines.append('common (shared racial / wand / pet actions): %d spell names, UNKNOWN %d (+%d allowed)' % (
                data['actions'], len(data['unknown']), len(data['allowed'])))
        else:
            lines.append('%s: %d action spell names, UNKNOWN %d (+%d allowed), UNUSED %d%s' % (
                klass, data['actions'], len(data['unknown']), len(data['allowed']), len(shown),
                '' if everything else ' trainer-taught (of %d learnable names)' % len(data['unused'])))
        for name, places in sorted(data['unknown'].items()):
            lines.append('  UNKNOWN %-34s %s' % (name, places[0] + (' (+%d more)' % (len(places) - 1) if len(places) > 1 else '')))
        for name, (places, reason) in sorted(data['allowed'].items()):
            lines.append('  allowed %-34s %s' % (name, reason))
        if shown:
            parts = []
            for name, entry in shown:
                level = '' if entry['level'] is None else ' L%d' % entry['level']
                parts.append('%s%s%s' % (name, '*' if entry['referenced'] else '', level))
            lines.append('  UNUSED  ' + '; '.join(parts))
    for kind, detail in result['problems']:
        lines.append('%s %s' % (kind, detail))
    for klass, name in result['stale']:
        lines.append('STALE allow row: %s / %s' % (klass, name))
    if fence:
        lines.append(fence)
    return '\n'.join(lines)


def failures(result):
    out = []
    for klass, data in result['classes'].items():
        for name, places in sorted(data['unknown'].items()):
            if klass == 'common':
                out.append('shared/pet spell name "%s" is not in the snapshot (%s); if the spell exists on Forever, '
                           'refresh the snapshot with forever/tools/spell_audit_extract.py, else add an allow.csv row '
                           'with a reason' % (name, places[0]))
            else:
                out.append('%s: spell name "%s" is not on Forever for that class (%s)' % (klass, name, places[0]))
    out.extend('%s %s' % (k, d) for k, d in result['problems'] if k == 'UNCLASSIFIED')
    out.extend('allow.csv row no longer needed: %s / %s' % key for key in result['stale'])
    return out


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--class', dest='only_class', choices=CLASSES)
    parser.add_argument('--all', action='store_true', help='UNUSED also lists line-only and talent-only names')
    parser.add_argument('--markdown', action='store_true')
    args = parser.parse_args(argv[1:])
    result = audit(args.only_class)
    print(render(result, args.all, args.markdown))
    problems = failures(result)
    if problems:
        print('\nFAIL: %d problem(s)' % len(problems), file=sys.stderr)
        for line in problems:
            print('  ' + line, file=sys.stderr)
        return 1
    print('\nOK: every action spell name resolves or is allowed with a reason')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
