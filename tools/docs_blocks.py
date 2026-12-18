#!/usr/bin/env python3
"""Locate the generated blocks in the mixed-content docs and compare/restore authored text."""
import argparse
import hashlib
import re
import sys
from pathlib import Path

WANT_ROW = re.compile(r"^\| Run .+ with a bot party \| \[.+ guide\]\(play/dungeons/[^)]+\) \|$", re.I)
PLAYER_ROW = re.compile(r"^\| \[.+ guide\]\(play/dungeons/[^)]+\) \| .+ \|$", re.I)

DOC_BLOCKS = {
    "docs/manifest.yaml": [
        ("# BEGIN generated: dungeon-guides", "# END generated: dungeon-guides"),
    ],
    "docs/play/dungeons-and-raids.md": [
        ("<!-- BEGIN generated: dungeon-guides -->", "<!-- END generated: dungeon-guides -->"),
    ],
    "docs/play/dungeon-reference.md": [
        ("<!-- BEGIN generated: shipped-plans -->", "<!-- END generated: shipped-plans -->"),
        ("<!-- BEGIN generated: raid-plans -->", "<!-- END generated: raid-plans -->"),
    ],
}


def _row_hit(line):
    text = line.rstrip("\r\n")
    return bool(WANT_ROW.match(text) or PLAYER_ROW.match(text))


def authored_view(rel, text):
    lines = text.splitlines(keepends=True)
    if rel == "docs/README.md":
        return "".join(line for line in lines if not _row_hit(line))
    pairs = DOC_BLOCKS.get(rel)
    if pairs is None:
        raise ValueError("unknown generated docs file %s" % rel)
    begins = {begin: end for begin, end in pairs}
    out = []
    skipping_end = None
    for line in lines:
        stripped = line.strip()
        if skipping_end is not None:
            if stripped == skipping_end:
                skipping_end = None
                out.append(line)
            continue
        if stripped in begins:
            skipping_end = begins[stripped]
            out.append(line)
            continue
        out.append(line)
    return "".join(out)


def _marker_blocks(rel, lines):
    spans = []
    search_from = 0
    for begin, end in DOC_BLOCKS[rel]:
        start = end_at = None
        for index in range(search_from, len(lines)):
            stripped = lines[index].strip()
            if start is None and stripped == begin:
                start = index
            elif start is not None and stripped == end:
                end_at = index
                break
        if start is None or end_at is None:
            raise ValueError("%s: missing %r / %r markers" % (rel, begin, end))
        spans.append((start, end_at))
        search_from = end_at + 1
    return spans


def _row_runs(lines):
    runs = []
    start = None
    for index, line in enumerate(lines):
        hit = _row_hit(line)
        if hit and start is None:
            start = index
        elif not hit and start is not None:
            runs.append((start, index))
            start = None
    if start is not None:
        runs.append((start, len(lines)))
    return runs


def restore_generated(rel, base_text, current_text):
    base_lines = base_text.splitlines(keepends=True)
    current_lines = current_text.splitlines(keepends=True)
    out = list(current_lines)
    if rel == "docs/README.md":
        current_runs = _row_runs(current_lines)
        base_runs = _row_runs(base_lines)
        if len(current_runs) != len(base_runs):
            raise ValueError("%s: generated row blocks do not match the accepted copy" % rel)
        for (cur_start, cur_end), (base_start, base_end) in reversed(list(zip(current_runs, base_runs))):
            out[cur_start:cur_end] = base_lines[base_start:base_end]
        return "".join(out)
    if rel not in DOC_BLOCKS:
        raise ValueError("unknown generated docs file %s" % rel)
    current_spans = _marker_blocks(rel, current_lines)
    base_spans = _marker_blocks(rel, base_lines)
    for (cur_start, cur_end), (base_start, base_end) in reversed(list(zip(current_spans, base_spans))):
        out[cur_start + 1:cur_end] = base_lines[base_start + 1:base_end]
    return "".join(out)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--authored-digest", nargs=2, metavar=("REL", "FILE"))
    parser.add_argument("--restore-generated", nargs=3, metavar=("REL", "BASE", "CURRENT"))
    args = parser.parse_args(argv)
    try:
        if args.authored_digest:
            rel, filename = args.authored_digest
            text = Path(filename).read_text(encoding="utf-8")
            print(hashlib.sha256(authored_view(rel, text).encode("utf-8")).hexdigest())
            return 0
        if args.restore_generated:
            rel, base_name, current_name = args.restore_generated
            base = Path(base_name).read_text(encoding="utf-8")
            current = Path(current_name).read_text(encoding="utf-8")
            Path(current_name).write_text(restore_generated(rel, base, current), encoding="utf-8")
            return 0
    except (OSError, ValueError) as error:
        print("docs_blocks: %s" % error, file=sys.stderr)
        return 2
    parser.error("one of --authored-digest or --restore-generated is required")


if __name__ == "__main__":
    sys.exit(main())
