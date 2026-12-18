#!/usr/bin/env python3
"""Generate the shared dungeon guide lists and the dungeon-reference tables.

The per-dungeon files are the source: each guide in docs/play/dungeons/*.md carries the fields
for the shared lists in its front matter, and each plan without a guide carries a small JSON
entry in forever/data/plans/reference/<plan>.json.  This tool rebuilds the marker-bounded blocks
in docs/README.md, docs/manifest.yaml, docs/play/dungeons-and-raids.md and
docs/play/dungeon-reference.md from those files, the plan SQL under forever/sql/world and the
boss names in data/boss/names.json.

    python3 tools/gen_docs_lists.py          # rewrite the generated blocks
    python3 tools/gen_docs_lists.py --check  # exit 1 when a committed copy is stale

Rows are ordered by each source's order field; ties are broken by plan name.
"""
import argparse
import csv
import glob
import json
import os
import re
import sys
from pathlib import Path

import yaml

from docs_blocks import PLAYER_ROW, WANT_ROW

HERE = Path(__file__).resolve().parent
DEFAULT_ROOT = HERE.parent


def _tool_paths(root):
    """Import the plan parser and migration replay helpers from the checkout."""
    forever_tools = Path(__file__).resolve().parent.parent / "forever" / "tools"
    if str(forever_tools) not in sys.path:
        sys.path.insert(0, str(forever_tools))
    import plan_rows_forever as P
    import test_plan_rows_forever as T
    return P, T


FRONTMATTER = re.compile(r"^---\s*\n(.*?)\n---", re.S)
MARKER = "<!-- {kind} {name} -->"
YAML_MARKER = "{indent}# {kind} {name}"

GUIDE_FIELDS = ("id", "title", "category", "summary", "plan", "map", "dungeon", "order",
                "reference_order", "level", "proof", "proof_date", "players_blurb", "guide_blurb")


def parse_frontmatter(path):
    text = path.read_text(encoding="utf-8")
    match = FRONTMATTER.match(text)
    if not match:
        raise ValueError("%s: missing YAML front matter" % path)
    data = yaml.safe_load(match.group(1))
    if not isinstance(data, dict):
        raise ValueError("%s: front matter is not a mapping" % path)
    return data


def load_guides(root):
    guides = {}
    directory = root / "docs" / "play" / "dungeons"
    if not directory.is_dir():
        raise ValueError("missing %s" % directory)
    for path in sorted(directory.glob("*.md")):
        fm = parse_frontmatter(path)
        missing = [field for field in GUIDE_FIELDS if field not in fm]
        if missing:
            raise ValueError("%s: guide front matter is missing %s" % (path.relative_to(root),
                                                                       ", ".join(missing)))
        plan = str(fm["plan"])
        if plan in guides:
            raise ValueError("duplicate guide for plan %s: %s and %s" % (
                plan, guides[plan]["file"], path.relative_to(root)))
        rel = path.relative_to(root).as_posix()
        fm["file"] = rel
        fm["docs_path"] = rel[len("docs/"):]
        fm["name"] = str(fm["dungeon"])
        fm["reference_name"] = str(fm.get("reference_name") or fm["dungeon"])
        fm["order"] = int(fm["order"])
        fm["reference_order"] = int(fm["reference_order"])
        fm["map"] = str(fm["map"])
        fm["level"] = int(fm["level"])
        fm["group"] = "dungeon"
        fm["status"] = proven_status(fm)
        if fm.get("reference_bosses"):
            fm["bosses"] = str(fm["reference_bosses"])
        guides[plan] = fm
    return guides


def proven_status(fm):
    text = "Proven: %s, level %d, %s" % (fm["proof"], int(fm["level"]), fm["proof_date"])
    note = fm.get("proof_note")
    if note:
        text += " (%s)" % note
    return text


def load_reference(root, guides):
    plans = {}
    directory = root / "forever" / "data" / "plans" / "reference"
    if not directory.is_dir():
        raise ValueError("missing %s" % directory)
    for path in sorted(directory.glob("*.json")):
        data = json.loads(path.read_text(encoding="utf-8"))
        plan = data.get("plan") or path.stem
        if plan != path.stem:
            raise ValueError("%s: plan %r does not match the file name" % (path.relative_to(root), plan))
        if plan in guides:
            raise ValueError("%s: %s already has a guide; remove the reference file" % (path.relative_to(root), plan))
        if plan in plans:
            raise ValueError("duplicate reference entry for plan %s" % plan)
        for field in ("name", "group", "order", "map"):
            if field not in data:
                raise ValueError("%s: missing %s" % (path.relative_to(root), field))
        if data["group"] not in ("dungeon", "raid"):
            raise ValueError("%s: unknown group %r (expected dungeon or raid)" % (
                path.relative_to(root), data["group"]))
        data["plan"] = plan
        data["order"] = int(data["order"])
        data["file"] = path.relative_to(root).as_posix()
        plans[plan] = data
    for plan, fm in guides.items():
        if plan in plans:
            raise ValueError("plan %s has both a guide and %s" % (plan, plans[plan]["file"]))
        plans[plan] = fm
    return plans


def _plan_metadata_where(plan, where_clause, source, stmt, T):
    """Plan predicate and evaluable guards from a WHERE on ai_dungeon_plan."""
    plan_value = None
    guards = []
    for clause in T._split_outside(where_clause, r"\s+AND\s+"):
        match = re.fullmatch(r"`?plan`?\s*=\s*'([^']*)'", clause, re.I)
        if match:
            if plan_value is not None and plan_value != match.group(1):
                raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
            plan_value = match.group(1)
            continue
        guards.append(clause)
    if plan_value is None:
        raise ValueError("%s: cannot apply plan metadata statement without a plan predicate: %s" % (
            source, stmt[:120]))
    if plan_value != plan:
        return plan_value, None
    parsed = []
    for clause in guards:
        match = re.fullmatch(r"`?(\w+)`?\s*=\s*('[^']*'|-?\d+(?:\.\d+)?)", clause, re.I)
        if not match:
            raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
        column = match.group(1).lower()
        if column not in ("map", "comment"):
            raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
        parsed.append((column, T._parse_sql_literal(match.group(2))))
    return plan_value, parsed


def _apply_plan_metadata(plan, map_id, comment, text, source, T):
    values = {"map": int(map_id), "comment": str(comment)}
    for stmt in T._split_sql_statements(text):
        if not re.search(r"ai_dungeon_plan", stmt, re.I):
            continue
        m_upd = re.match(r"^UPDATE\s+`?ai_dungeon_plan`?\s+SET\s+", stmt, re.I | re.S)
        if m_upd:
            parts = T._split_outside(stmt[m_upd.end():], r"\s+WHERE\s+")
            if len(parts) < 2:
                raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
            set_part, where_part = parts[0], " WHERE ".join(parts[1:])
            plan_value, guards = _plan_metadata_where(plan, where_part, source, stmt, T)
            if plan_value != plan:
                continue
            assigns = {}
            for item in T._split_outside(set_part, r"\s*,\s*"):
                match = re.match(r"^`?(\w+)`?\s*=\s*(.+)$", item, re.S)
                if not match:
                    raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
                column = match.group(1).lower()
                literal = T._parse_sql_literal(match.group(2))
                if literal is None:
                    raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
                if column in ("map", "comment"):
                    assigns[column] = literal
            if any(values[column] != value for column, value in guards):
                continue
            if "map" in assigns:
                value = assigns["map"]
                if isinstance(value, bool) or not isinstance(value, int):
                    raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
                values["map"] = value
            if "comment" in assigns:
                value = assigns["comment"]
                if not isinstance(value, str):
                    raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
                values["comment"] = value
            continue
        m_del = re.match(r"^DELETE\s+FROM\s+`?ai_dungeon_plan`?\s+WHERE\s+(.+)$", stmt, re.I | re.S)
        if m_del:
            plan_value, guards = _plan_metadata_where(plan, m_del.group(1), source, stmt, T)
            if plan_value != plan:
                continue
            if any(values[column] != value for column, value in guards):
                continue
            raise ValueError("%s: cannot apply plan row deletion: %s" % (source, stmt[:120]))
        if re.match(r"^(?:INSERT(?:\s+IGNORE)?|REPLACE)\s+INTO\s+`?ai_dungeon_plan`?\b", stmt, re.I):
            if f"'{plan}'" in stmt:
                raise ValueError("%s: cannot apply plan row insert: %s" % (source, stmt[:120]))
            continue
        if re.match(r"^(?:ALTER\s+TABLE|CREATE\s+TABLE|DROP\s+TABLE|SET)\b", stmt, re.I):
            continue
        if re.search(r"\b(?:INSERT|REPLACE|DELETE|UPDATE)\b", stmt, re.I):
            raise ValueError("%s: cannot apply plan metadata statement: %s" % (source, stmt[:120]))
    return values["map"], values["comment"]


def load_plan_states(root, P, T):
    sql_dir = root / "forever" / "sql" / "world"
    files = sorted(sql_dir.glob("*.sql"))
    if not files:
        raise ValueError("no plan SQL under %s" % sql_dir)
    texts = {}
    shipped = {}
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        texts[path] = text
        if "INSERT INTO `ai_dungeon_plan`" not in text:
            continue
        try:
            table = P.parse_sql(text)
        except Exception:
            continue
        if "ai_dungeon_plan" not in table or not table["ai_dungeon_plan"][1]:
            continue
        row = table["ai_dungeon_plan"][1][0]
        name = row.get("plan")
        if not name:
            continue
        if name not in shipped or path.name > shipped[name][0].name:
            shipped[name] = (path, int(row["map"]), str(row.get("comment", "")))

    order = sorted(texts)
    states = {}
    unscoped_steps = {}
    unscoped_meta = {}

    def step_relevant(path, text, plan):
        if plan in text:
            return T._writes_plan_steps(text, plan)
        if path not in unscoped_steps:
            unscoped_steps[path] = T._writes_plan_steps(text, "\0")
        return unscoped_steps[path]

    def metadata_relevant(path, text, plan):
        if plan in text:
            return True
        if path not in unscoped_meta:
            try:
                _apply_plan_metadata("\0", 0, "", text, path.name, T)
            except ValueError:
                unscoped_meta[path] = True
            else:
                unscoped_meta[path] = False
        return unscoped_meta[path]

    def rows_for(plan):
        if plan in states:
            return states[plan]
        if plan not in shipped:
            raise ValueError("no ai_dungeon_plan row for %s" % plan)
        base_path, map_id, comment = shipped[plan]
        base_name = base_path.name
        rows, units = T.apply_migration({}, [], texts[base_path], plan, source=base_name)
        for path in order:
            if path.name <= base_name:
                continue
            text = texts[path]
            if "ai_dungeon_plan" in text and metadata_relevant(path, text, plan):
                map_id, comment = _apply_plan_metadata(plan, map_id, comment, text, path.name, T)
            if "ai_dungeon_step" in text and step_relevant(path, text, plan):
                rows, units = T.apply_migration(rows, units, text, plan, source=path.name)
        shipped[plan] = (base_path, map_id, comment)
        states[plan] = rows
        return rows

    return shipped, rows_for


def load_boss_sql_names(root, P):
    names = {}
    sql_dir = root / "forever" / "sql" / "world"
    for path in sorted(sql_dir.glob("*.sql")):
        text = path.read_text(encoding="utf-8", errors="replace")
        if "ai_dungeon_boss" not in text:
            continue
        try:
            table = P.parse_sql(text)
        except Exception:
            continue
        for row in table.get("ai_dungeon_boss", (None, []))[1]:
            entry = row.get("entry")
            name = row.get("name")
            if entry is not None and isinstance(name, str) and name.strip():
                names[int(entry)] = name.strip()
    return names


def load_names(root, P):
    path = root / "data" / "boss" / "names.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    creatures = data.get("creatures", {})
    names = {int(entry): info["name"] for entry, info in creatures.items() if isinstance(info, dict) and info.get("name")}
    aliases = {}
    abilities = root / "data" / "boss" / "boss_abilities.csv"
    if abilities.is_file():
        with abilities.open(newline="", encoding="utf-8") as handle:
            for row in csv.DictReader(handle):
                if row.get("row") == "alias" and row.get("boss") and row.get("key"):
                    try:
                        aliases[int(row["key"])] = int(row["boss"])
                    except ValueError:
                        pass
    for entry, target in aliases.items():
        if entry not in names and target in names:
            names[entry] = names[target]
    for entry, name in load_boss_sql_names(root, P).items():
        names.setdefault(entry, name)
    return names


def default_status(comment):
    text = comment.lower()
    if "not mapped" in text:
        return "Draft (not mapped, not live-checked)"
    if "mapped" in text and "draft" not in text:
        return "Mapped (not live-checked)"
    if "live-checked" in text and "not live-checked" not in text:
        return "Live-checked"
    if "draft" in text:
        return "Draft (not live-checked)"
    raise ValueError("cannot read a run status from plan comment %r" % comment)


def default_bosses(plan, rows, names):
    steps = [(key, rows[key]) for key in sorted(rows) if rows[key].get("kind") == "boss"]
    picked = []
    for _key, step in steps:
        entry = int(step["entry"])
        try:
            name = names[entry]
        except KeyError:
            raise ValueError("plan %s: no name for boss entry %d" % (plan, entry))
        picked.append("%s (%d)" % (name, entry))
    if not picked:
        raise ValueError("plan %s: no boss steps found" % plan)
    return ", ".join(picked)


def known_step_entries(rows):
    """Every creature entry a plan step names (the step's own entry and its `entries` adds)."""
    known = set()
    for step in rows.values():
        value = step.get("entry")
        if value is not None:
            try:
                known.add(int(value))
            except (TypeError, ValueError):
                pass
        for part in str(step.get("entries") or "").split(","):
            part = part.strip()
            if part.isdigit():
                known.add(int(part))
    return known


def validate_bosses(plan, override, rows):
    """An authored boss list must name the plan's `boss` steps in order; extra notes must name step entries."""
    boss_entries = [int(rows[key]["entry"]) for key in sorted(rows)
                    if rows[key].get("kind") == "boss"]
    if not boss_entries:
        return
    mentioned = [int(value) for value in re.findall(r"\(\s*(\d+)", str(override))]
    boss_set = set(boss_entries)
    listed = [entry for entry in mentioned if entry in boss_set]
    if listed != boss_entries:
        raise ValueError("%s: bosses override lists %s, the plan's boss steps are %s" % (
            plan, listed, boss_entries))
    referenced = []
    for group in re.findall(r"\(([^)]*)\)", str(override)):
        referenced.extend(int(value) for value in re.findall(r"(?<![\d-])\d+(?![\d-])", group))
    known = known_step_entries(rows) | boss_set
    unknown = sorted({entry for entry in referenced if entry not in known})
    if unknown:
        raise ValueError("%s: bosses override names entries not in the plan: %s" % (
            plan, ", ".join(str(entry) for entry in unknown)))


def yaml_scalar(value):
    """A one-line YAML scalar that parses back to `value` (JSON-style quoted if it contains a newline)."""
    text = str(value)
    if "\n" in text:
        return json.dumps(text)
    dumped = yaml.safe_dump(text, allow_unicode=True, width=100000)
    if dumped.endswith("\n...\n"):
        dumped = dumped[:-5]
    return dumped.rstrip("\n")


def build_models(root):
    P, T = _tool_paths(root)
    guides = load_guides(root)
    plans = load_reference(root, guides)
    shipped, rows_for = load_plan_states(root, P, T)
    names = load_names(root, P)
    missing = sorted(set(shipped) - set(plans))
    if missing:
        raise ValueError("plans with no guide and no reference file: %s" % ", ".join(missing))
    extra = sorted(set(plans) - set(shipped))
    if extra:
        raise ValueError("reference entries for plans with no plan SQL: %s" % ", ".join(extra))
    models = {}
    for plan in sorted(plans):
        model = dict(plans[plan])
        row = rows_for(plan)
        if "bosses" not in model or not model["bosses"]:
            model["bosses"] = default_bosses(plan, row, names)
        else:
            validate_bosses(plan, model["bosses"], row)
        if "reference_name" not in model or not model["reference_name"]:
            model["reference_name"] = model["name"]
        if "status" not in model or not model["status"]:
            model["status"] = default_status(shipped[plan][2])
        sql_map = int(shipped[plan][1])
        authored = str(model.get("map", "")).strip()
        if not authored.isdigit() or int(authored) != sql_map:
            raise ValueError("%s: map %s does not match plan %s's SQL map %d" % (
                model.get("file", plan), model.get("map"), plan, sql_map))
        model["map"] = str(sql_map)
        models[plan] = model
    return guides, models


def replace_block(text, begin_marker, end_marker, body, path):
    lines = text.splitlines()
    start = [i for i, line in enumerate(lines) if line.strip() == begin_marker.strip()]
    end = [i for i, line in enumerate(lines) if line.strip() == end_marker.strip()]
    if len(start) != 1 or len(end) != 1 or end[0] < start[0]:
        raise ValueError("%s: expected one %r / %r pair" % (path, begin_marker, end_marker))
    body_lines = body.splitlines()
    out = lines[:start[0] + 1] + body_lines + lines[end[0]:]
    return "\n".join(out) + ("\n" if text.endswith("\n") else "")


def replace_rows(text, predicate, body, path, what):
    lines = text.splitlines()
    hits = [i for i, line in enumerate(lines) if predicate(line)]
    if not hits:
        raise ValueError("%s: no %s rows found" % (path, what))
    if hits != list(range(hits[0], hits[-1] + 1)):
        raise ValueError("%s: %s rows are not one contiguous block" % (path, what))
    body_lines = body.splitlines()
    out = lines[:hits[0]] + body_lines + lines[hits[-1] + 1:]
    return "\n".join(out) + ("\n" if text.endswith("\n") else "")


def render_documents(root, originals=None):
    guides, models = build_models(root)
    guide_list = sorted(guides.values(), key=lambda g: (g["order"], g["plan"]))
    plans = sorted(models.values(),
                   key=lambda p: (p["group"] != "dungeon",
                                  p.get("reference_order", p.get("order", 0)), p["plan"]))

    def guide_link(title):
        return title[:-len(" Guide")] + " guide" if title.endswith(" Guide") else title + " guide"

    want_rows = []
    player_rows = []
    for guide in guide_list:
        rel = guide["docs_path"]
        label = guide_link(guide["title"])
        want_rows.append("| Run %s with a bot party | [%s](%s) |" % (
            guide["name"], label, rel))
        player_rows.append("| [%s](%s) | %s |" % (
            label, rel, guide["players_blurb"]))

    manifest_rows = []
    for guide in guide_list:
        manifest_rows.append("  - id: %s" % guide["id"])
        manifest_rows.append("    path: %s" % guide["docs_path"])
        manifest_rows.append("    category: %s" % guide["category"])
        manifest_rows.append("    summary: %s" % yaml_scalar(guide["summary"]))

    guide_bullets = []
    for guide in guide_list:
        title = guide["title"]
        if title.endswith(" Guide"):
            title = title[:-len(" Guide")]
        guide_bullets.append("- [%s](dungeons/%s): %s." % (
            title, os.path.basename(guide["file"]), guide["guide_blurb"]))

    def plan_rows(group):
        rows = []
        for model in plans:
            if model["group"] != group:
                continue
            rows.append("| %s | %s | `%s` | %s | %s |" % (
                model["reference_name"], model["map"], model["plan"],
                model["bosses"], model["status"]))
        return rows

    def read_doc(rel):
        text = (root / rel).read_text(encoding="utf-8")
        if originals is not None:
            originals[rel] = text
        return text

    docs = {}
    readme_path = root / "docs" / "README.md"
    text = read_doc("docs/README.md")
    text = replace_rows(text, lambda line: bool(WANT_ROW.match(line)), "\n".join(want_rows),
                        "docs/README.md", "guide want")
    text = replace_rows(text, lambda line: bool(PLAYER_ROW.match(line)), "\n".join(player_rows),
                        "docs/README.md", "guide player")
    docs["docs/README.md"] = text

    manifest_path = root / "docs" / "manifest.yaml"
    text = read_doc("docs/manifest.yaml")
    text = replace_block(text, YAML_MARKER.format(indent="  ", kind="BEGIN", name="generated: dungeon-guides"),
                         YAML_MARKER.format(indent="  ", kind="END", name="generated: dungeon-guides"),
                         "\n".join(manifest_rows), "docs/manifest.yaml")
    docs["docs/manifest.yaml"] = text

    raids_path = root / "docs" / "play" / "dungeons-and-raids.md"
    text = read_doc("docs/play/dungeons-and-raids.md")
    text = replace_block(text, MARKER.format(kind="BEGIN", name="generated: dungeon-guides"),
                         MARKER.format(kind="END", name="generated: dungeon-guides"),
                         "\n".join(guide_bullets), "docs/play/dungeons-and-raids.md")
    docs["docs/play/dungeons-and-raids.md"] = text

    reference_path = root / "docs" / "play" / "dungeon-reference.md"
    text = read_doc("docs/play/dungeon-reference.md")
    dungeon_table = "\n".join([
        "| Dungeon | Map | Plan | Bosses in plan order | Run status |",
        "| :--- | :---: | :--- | :--- | :--- |",
    ] + plan_rows("dungeon"))
    raid_table = "\n".join([
        "| Raid | Map | Plan | Bosses in plan order | Run status |",
        "| :--- | :---: | :--- | :--- | :--- |",
    ] + plan_rows("raid"))
    text = replace_block(text, MARKER.format(kind="BEGIN", name="generated: shipped-plans"),
                         MARKER.format(kind="END", name="generated: shipped-plans"),
                         dungeon_table, "docs/play/dungeon-reference.md")
    text = replace_block(text, MARKER.format(kind="BEGIN", name="generated: raid-plans"),
                         MARKER.format(kind="END", name="generated: raid-plans"),
                         raid_table, "docs/play/dungeon-reference.md")
    docs["docs/play/dungeon-reference.md"] = text
    return docs


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="exit 1 when a committed copy is stale")
    parser.add_argument("--root", default=str(DEFAULT_ROOT), help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    root = Path(args.root).resolve()
    originals = {}
    try:
        docs = render_documents(root, originals)
    except ValueError as error:
        print("gen_docs_lists: %s" % error, file=sys.stderr)
        return 2
    if args.check:
        stale = []
        for rel, text in docs.items():
            path = root / rel
            try:
                committed = path.read_text(encoding="utf-8")
            except FileNotFoundError:
                committed = None
            if committed != text:
                stale.append(rel)
        if stale:
            for rel in stale:
                print("gen_docs_lists: stale: %s" % rel, file=sys.stderr)
            print("gen_docs_lists: run python3 tools/gen_docs_lists.py", file=sys.stderr)
            return 1
        print("gen_docs_lists: up to date (%d docs)" % len(docs))
        return 0
    # The render read each file once; reject a save that landed before any output is written.
    changed_while_rendering = []
    for rel, original in originals.items():
        path = root / rel
        try:
            current = path.read_text(encoding="utf-8")
        except FileNotFoundError:
            current = None
        if current != original:
            changed_while_rendering.append(rel)
    if changed_while_rendering:
        for rel in changed_while_rendering:
            print("gen_docs_lists: %s changed while rendering; refusing to overwrite" % rel,
                  file=sys.stderr)
        return 2
    changed = []
    for rel, text in docs.items():
        if originals[rel] == text:
            continue
        path = root / rel
        try:
            current = path.read_text(encoding="utf-8")
        except FileNotFoundError:
            current = None
        if current != originals[rel]:
            print("gen_docs_lists: %s changed while rendering; refusing to overwrite" % rel,
                  file=sys.stderr)
            return 2
        path.write_text(text, encoding="utf-8")
        changed.append(rel)
    if changed:
        for rel in changed:
            print("gen_docs_lists: wrote %s" % rel)
    else:
        print("gen_docs_lists: up to date (%d docs)" % len(docs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
