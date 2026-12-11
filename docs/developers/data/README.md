---
id: developers-data
title: Developer Reference Data
category: developers
summary: Tab-separated reference tables for the Forever build's capabilities, donor provenance, spell coverage, and talent builds.
tags: [developer, data, tsv, reference]
---

# Developer Reference Data

Tab-separated reference tables (`.tsv`). People read them; the build does not. Each file is a ledger with its own columns.

| File | Content | State |
| :--- | :--- | :--- |
| `capabilities.tsv` | Forever-build capability inventory: area, what it does, whether it is in the build, the owner files, and the check that proves it. | Current for the Forever build. |
| `donor-map.tsv` | Donor provenance: repository and commit, the area read, the local owner, keep/adapt/reject, and whether the local code is in the Forever build. | Current for the Forever build. |
| `spell-coverage.tsv` | Per-class spell catalogue from the Turtle-era audit (spell ids, acquisition, action/trigger mapping). | Reference only: not regenerated for ForeverCore data. |
| `talent-builds.tsv` | Turtle-era 1.12 talent presets and learning orders. | Reference only: Forever bots spend talents along `forever/data/waterys/talent-builds.csv` (the level-60 picks of Forever players, spent in file order). |
| `spec-audit-<class>.tsv` | Per-spec level-60 audit, one file per class: each spec's rotation spells and whether that spec learns them at level 60, its TB build steps mapped to the Forever build, the class's conditions that cannot fire for the spec, and the spells the class learns that no action casts. | Current for the Forever build; regenerate with `python3 forever/tools/spec_audit.py --write` (`--check` fails on a hand edit). |

`forever/data/waterys/forever-rotation-spells.csv` is the committed name proof for the rotation rows the Forever build casts: one line per action, with the spell id, skill line and acquire method the local client's `SpellName.db2` and `SkillLineAbility.db2` (build 70959) give it, or `live .tb spells` for a name the client's skill-line table does not carry (a hotfix-only or talent-only spell); a `live` id the name table does not carry must be listed by another client spell table, so a made-up id fails. `forever/tools/gen_forever_rotation_spells.py <dbc dir> <in list> <out csv>` regenerates it from `forever-rotation-spells.in.csv`; `forever/tools/test_forever_spell_rows.py` fails when a Forever row's action has no line, when that line names another spell, or when the input list and the committed rows disagree. The client files are never committed.

`tools/spell_audit.py` is the check that every spell name an action casts exists on Forever for its class: it reads the action names from `ai/playerbot/strategy/<class>/*Actions.{h,cpp}` (including a literal pushed onto a runtime `...Spells` list, such as the Polymorph variants) and resolves each against `forever/data/spell-audit/class-spells.csv`, a snapshot of what each class can learn (class trainers, the class skill lines of the client's `SkillLineAbility.db2`, and the talent trees), so it needs no server. It prints UNKNOWN (a name no spell of the class carries: the action would be skipped silently) and UNUSED (a spell the class learns that no action casts) per class. `tools/test_spell_audit_wiring.py` runs it in CI and fails on a new UNKNOWN; a name kept on purpose (a Turtle-only action, a pseudo-action) goes into `forever/data/spell-audit/allow.csv` with a reason, and a row there that is no longer needed fails the test too. `forever/tools/spell_audit_extract.py` rewrites the snapshot from a box's client data and world database (the select statements are in its header); the snapshot is generated, never hand-edited. It replaces the hand-kept `forever/data/waterys/forever-spell-ids.csv` as the check (that file stays only because `forever/data/slice11/gen_spells.py` reads its names).

When a capability or donor row changes, update the table in the same change. When the Forever data set or the engine registry changes, the first two tables are the ones to re-check; `spell-coverage.tsv` is still a Turtle-era ledger whose Forever rows are corrected only where the engine casts something different. Rows marked `not on Forever` in `spell-coverage.tsv` (and `drop` rows in `forever/data/waterys/spell-replacements.csv`) record spell names whose actions and triggers wait to be removed in their per-class PR.

`forever/tools/spec_audit.py` is the per-spec view of the same snapshot: for every spec of every class it lists the rotation spells its strategy files name (resolved through the class's action creators), its TB build steps mapped to the Forever build, and the `HasSpell`/`HasAura`/talent conditions that can never fire. The known-at-60 model is static: auto-train teaches the class-trainer spells, then the class skill-line pass, then the `kBookSpells` rows of `forever/src/host/TbAutoTrainPure.h`; a talent row counts only when the spec's build takes that node, and a class-line-only row is `line-only`. Issue #210 phase C proves the model on a live dummy; until then the tables measure, they do not decide a rotation.
