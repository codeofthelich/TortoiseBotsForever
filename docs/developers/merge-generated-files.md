---
id: developers-merge-generated-files
title: Merging CHANGELOG and Generated Files
category: developers
summary: "How .gitattributes keeps both sides of CHANGELOG.md, and how a merge driver plus a regen step rebuild generated files instead of hand-merging them."
tags: [git, merge, generated-files, changelog, contributing]
relates_to:
  - developers-architecture
---

# Merging CHANGELOG and Generated Files

These files in this repository are generated from source and must not be hand-merged:

| File | Generator |
| :--- | :--- |
| `docs/server/config-keys.md` | `python3 forever/tools/gen_aiplayerbot_conf.py` |
| `forever/conf/aiplayerbot.conf.dist` | `python3 forever/tools/gen_aiplayerbot_conf.py` |
| `runtime/DecisionCaptureFields.gen.h` | `python3 tools/gen_decision_capture.py` |
| `docs/README.md`, `docs/manifest.yaml`, `docs/play/dungeons-and-raids.md`, `docs/play/dungeon-reference.md` | `python3 tools/gen_docs_lists.py` (from the guide front matter, `forever/data/plans/reference/*.json` and the plan SQL) |
| `forever/data/forever-instances.csv`, `forever/docs/FOREVER-INSTANCES.md` | `forever/tools/forever_instances.py` (from the pinned core, when a checkout at that pin is present; `--check` fails when stale) |
| `tools/observability/web/data/boss_abilities.json`, `tools/observability/web/data/trash_abilities.json` | `python3 tools/boss_data.py build` (`check` fails when stale) |
| `tools/observability/internal/bosstactics/raids.csv` | byte copy of `data/boss/raids.csv` |

The per-dungeon files are the sources for the shared lists: a guide carries its `plan`, `map`, `dungeon`, order,
proof, level, blurbs and optional reference overrides in `docs/play/dungeons/<name>.md` front matter; a plan without a
guide has a small JSON entry in `forever/data/plans/reference/<plan>.json`. Never edit the guide rows or the
reference tables by hand: `python3 tools/gen_docs_lists.py --check` fails when a committed copy differs from the
generated one, and `tools/regen-after-merge.sh` runs the generator after a merge. Each guide front matter and each
reference JSON carries the plan's `map`, which the generator validates against the effective plan SQL map: it replays
plan metadata updates from the plan's defining INSERT onward in its own file and later migrations in filename order,
honors transaction boundaries, and compares guards with the column types. It reads every plan row in exporter-format
INSERTs and fails on unreadable plan definitions or unsupported migration shapes instead of leaving a stale row.

`forever/data/run-knobs-139.tsv` is **not** fully generated: its rows carry authored notes, so it merges
normally. Only its `file:line` citations move with the code, and `tools/regen-after-merge.sh` refreshes
them with `python3 forever/tools/test_run_knobs.py --fix` and then validates the table.

`CHANGELOG.md` is different: every line is one entry, so a merge must keep the entries from both sides.

`.gitattributes` at the repository root says so:

- `CHANGELOG.md merge=union` — the built-in union driver keeps the added lines of both sides. This works
  with no setup.

  Union never reports a conflict, so it can also duplicate: when both sides added the same line (a
  cherry-picked fix, a branch that already carried a dev entry), the merged file holds it twice, and
  lines both sides edited are kept in both versions. After a merge that touched `CHANGELOG.md`, check
  it with `git diff HEAD~1 -- CHANGELOG.md` (or `sort CHANGELOG.md | uniq -d` for exact duplicates)
  and remove the extra line before you push.
- the generated tables carry `merge=tbf-regen` — a custom driver that keeps our version and asks
  you to regenerate.
- `docs/README.md`, `docs/manifest.yaml`, `docs/play/dungeons-and-raids.md` and
  `docs/play/dungeon-reference.md` carry authored YAML front matter and prose around their generated rows and
  blocks, so they use the normal merge: an authored conflict stays a conflict instead of keeping both copies
  without reporting it. Resolve and stage the conflict, then `tools/regen-after-merge.sh` rebuilds the
  generated blocks (the guide rows and the reference tables) from the per-dungeon front matter and plan SQL.

## One-time setup

The `tbf-regen` driver has to be configured in each clone where you merge (worktrees of the same
clone share the configuration; the pending list is per worktree):

```sh
tools/setup-git-merge.sh
```

It sets `merge.tbf-regen.name` and `merge.tbf-regen.driver` to `tools/git-merge-regen.sh %O %A %B %P`.
Without it, git falls back to a normal 3-way merge of the generated files: you get conflict markers and
must resolve them by regenerating the file yourself (the union rule for `CHANGELOG.md` needs no driver).

## After a merge

When a merge changes a generated file on both sides, the driver keeps our copy, prints a reminder,
records the path in `.git/tbf-regen-pending` (per worktree) and leaves the file unresolved, so git
cannot commit the stale bytes. It runs with `set -eu`: a call without a path, a source file git cannot
read or a git command it cannot complete exits non-zero and stops the merge instead of recording a
half-written entry. Before committing the merge, run:

```sh
tools/regen-after-merge.sh
```

The script runs every generator once (config, decision capture, docs lists, boss data and, when a core
checkout at the pin is present, the instance tables), runs `python3 tools/boss_data.py check` after the boss
data build, then each generator's `--check` (and the run-knob table test), then
`python3 tools/verify_config_usage.py --conf forever/conf/aiplayerbot.conf.dist`. Any failing
step exits non-zero, including the config-usage check, so a config key nothing consumes stops the
merge like a stale generated file; the `--conf` scope makes only a key the generated config actually
advertises fatal, because the loader still reads legacy keys that no compiled file uses and the
generator deliberately leaves out (`docs/server/config-keys.md` lists them).
Only when all of them pass does it stage every output it validated (every generated file and the refreshed
run-knob table, which the generators read) and clear the pending list; an instance table whose core
checkout was missing is never staged automatically. A failure keeps the list and the
conflict and restores only the outputs the run actually wrote while they still hold the bytes the
generator wrote, so a concurrent save is never discarded and you can fix the source and run it again from
the same state; once the outputs are staged, a later failure leaves them staged for review instead.

It stages a conflicted generated file only when the pending record's ours/theirs blobs still match the
unmerged index stages. That rejects an entry left by an aborted merge, and a modify/delete conflict on
the same path (which never runs the driver). A generated conflict without a matching record is left
alone and the script stops before generating, so a modify/delete conflict keeps its surviving copy
until you resolve it by hand. Because the generators read the working tree, the script also refuses
while any generator input has uncommitted edits (other than the generated outputs): otherwise the
checks could pass on bytes that the commit does not record. It checks the inputs again after generating,
so an edit saved while the script ran also stops it. Stage or discard those edits first. It also refuses
when a generated file that merged cleanly has unstaged edits, or when the driver's copy of a conflicted
file was edited in place, so the generators do not overwrite them.

Running it explicitly with an empty list still runs the generators and checks, so a merge that changed
only a generator input cannot pass unnoticed; in that case the changes are left unstaged for you to
review, and you stage every output the script lists before committing. It also refuses when a generated
file is deleted in the index (a modify/delete you resolved as a deletion), so the generators cannot
recreate what you removed, and when an untracked or ignored source file sits under the generator input
trees (`ai`, `forever`, `runtime`, `docs/play/dungeons`, `data/boss` and `CMakeLists.txt`). When an instance
table is conflicted and no checkout at the pinned core is available, it fails and keeps the conflict rather
than staging our stale copy. For the mixed-content docs it compares the authored text with the accepted copy
and the generated bytes with what the generator wrote, so an authored edit saved during a run is never staged
or discarded: a failed run restores only the generated blocks and keeps the authored text. A save that lands
after those checks is rejected before staging because the staging expectation is the generator output hash
recorded immediately after generation, before validation, instead of being re-read from the worktree.

With a live pending record the script stages every output; review and commit:

```sh
git diff --cached
git commit --no-edit
```

With no live record, review and stage the outputs, then commit:

```sh
git status --short
git add forever/data/run-knobs-139.tsv docs/server/config-keys.md \
        forever/conf/aiplayerbot.conf.dist runtime/DecisionCaptureFields.gen.h \
        docs/README.md docs/manifest.yaml docs/play/dungeons-and-raids.md docs/play/dungeon-reference.md \
        forever/data/forever-instances.csv forever/docs/FOREVER-INSTANCES.md \
        tools/observability/web/data/boss_abilities.json \
        tools/observability/web/data/trash_abilities.json \
        tools/observability/internal/bosstactics/raids.csv
git commit --no-edit
```

The driver only runs when both sides change the same generated file, so a clean merge can also leave a
generated file stale. A merge that changes generator inputs should run the regen step before its commit;
merge with `git merge --no-ff --no-commit`, run the script, then commit. Merge stops for other conflicts
need those conflicts resolved **and staged** first; the script refuses to regenerate from conflict-marker
sources or an unmerged knob table. If a merge commit already exists (for example you regenerated after
committing), use `git commit --amend --no-edit`.

The decision replay fixture `tools/fixtures/decisions/synthetic-pull.json` is an output of the
`replay_decisions synth` tool, not of these Python generators, so it is not covered here; regenerate it
with that tool when a capture format change requires it.
