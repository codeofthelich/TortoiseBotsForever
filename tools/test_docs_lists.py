#!/usr/bin/env python3
"""Checks tools/gen_docs_lists.py against the repository and small throwaway fixtures."""

import contextlib
import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import yaml

REPO = Path(__file__).resolve().parent.parent
TOOL = REPO / "tools" / "gen_docs_lists.py"


def run_tool(root, *extra):
    return subprocess.run(
        [sys.executable, str(TOOL), "--root", str(root), *extra],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
    )


class DocsListsTest(unittest.TestCase):
    def make_fixture(self, root, guide_summary="The new guide."):
        (root / "docs/play/dungeons").mkdir(parents=True)
        (root / "docs/README.md").write_text(
            "# Docs\n\n"
            "| I want to... | Where to go |\n"
            "| :--- | :--- |\n"
            "| Other row | [Other](play/other.md) |\n"
            "| Run Old with a bot party | [Old guide](play/dungeons/old.md) |\n"
            "| Tail row | [Tail](play/tail.md) |\n\n"
            "| Page | What you find there |\n"
            "| :--- | :--- |\n"
            "| [Old guide](play/dungeons/old.md) | old blurb |\n",
            encoding="utf-8")
        (root / "docs/manifest.yaml").write_text(
            "nodes:\n"
            "  - id: keep\n"
            "  # BEGIN generated: dungeon-guides\n"
            "  - id: stale\n"
            "  # END generated: dungeon-guides\n",
            encoding="utf-8")
        (root / "docs/play/dungeons-and-raids.md").write_text(
            "# Raids\n\n"
            "<!-- BEGIN generated: dungeon-guides -->\n"
            "- [Old](dungeons/old.md): old.\n"
            "<!-- END generated: dungeon-guides -->\n\n"
            "Prose after the list.\n",
            encoding="utf-8")
        (root / "docs/play/dungeon-reference.md").write_text(
            "# Reference\n\n"
            "<!-- BEGIN generated: shipped-plans -->\n"
            "| Dungeon | Map | Plan | Bosses in plan order | Run status |\n"
            "| :--- | :---: | :--- | :--- | :--- |\n"
            "| Old | 1 | `old` | Old Boss (1) | Draft |\n"
            "<!-- END generated: shipped-plans -->\n\n"
            "Prose after the table.\n\n"
            "<!-- BEGIN generated: raid-plans -->\n"
            "| Raid | Map | Plan | Bosses in plan order | Run status |\n"
            "| :--- | :---: | :--- | :--- | :--- |\n"
            "<!-- END generated: raid-plans -->\n",
            encoding="utf-8")
        (root / "docs/play/dungeons/new.md").write_text(
            "---\n"
            "id: play-dungeons-new\n"
            "title: New Guide\n"
            "category: play\n"
            "summary: %s\n" % json.dumps(guide_summary) +
            "tags: [guide]\n"
            "plan: new_plan\n"
            "map: 999\n"
            "dungeon: New Instance\n"
            "order: 1\n"
            "reference_order: 1\n"
            "level: 20\n"
            "proof: full run\n"
            "proof_date: 2026-01-02\n"
            'players_blurb: "The new route."\n'
            'guide_blurb: "one pull, proven at level 20"\n'
            "---\n\n# New Guide\n",
            encoding="utf-8")
        (root / "forever/data/plans/reference").mkdir(parents=True)
        (root / "forever/data/plans/reference/ref_plan.json").write_text(json.dumps({
            "plan": "ref_plan",
            "name": "Ref Instance",
            "group": "dungeon",
            "order": 2,
            "map": 1000,
        }, indent=2) + "\n", encoding="utf-8")
        (root / "forever/sql/world").mkdir(parents=True)
        (root / "forever/sql/world/2026_01_01_00_plan.sql").write_text(
            "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `comment`) VALUES\n"
            "('new_plan', 999, 'plan v1, draft (not live-checked)');\n"
            "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `entries`, `comment`) VALUES\n"
            "('new_plan', 0, 0, 'boss', 100, '', 'boss'),\n"
            "('new_plan', 0, 1, 'boss', 101, '102', 'final encounter');\n",
            encoding="utf-8")
        (root / "forever/sql/world/2026_01_01_01_tortoisebots_plan_ref_plan.sql").write_text(
            "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `comment`) VALUES\n"
            "('ref_plan', 1000, 'plan v1, mapped');\n"
            "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `entries`, `comment`) VALUES\n"
            "('ref_plan', 0, 0, 'boss', 200, '', 'boss');\n",
            encoding="utf-8")
        (root / "data/boss").mkdir(parents=True)
        (root / "data/boss/names.json").write_text(json.dumps({
            "creatures": {
                "100": {"name": "Test Boss"},
                "101": {"name": "Final Boss"},
                "200": {"name": "Ref Boss"},
            },
        }), encoding="utf-8")
        (root / "data/boss/boss_abilities.csv").write_text(
            "map,boss,row,key,a,b,c,d,source\n", encoding="utf-8")

    def test_committed_docs_lists_are_current(self):
        result = run_tool(REPO, "--check")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("up to date", result.stdout)
        reference = (REPO / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
        self.assertIn("Darkmaster Gandling (1853)", reference)

    def test_rewrites_blocks_and_check_fails_when_stale(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)

            first = run_tool(root)
            self.assertEqual(first.returncode, 0, first.stdout)
            readme = (root / "docs/README.md").read_text(encoding="utf-8")
            self.assertIn("| Run New Instance with a bot party | [New guide](play/dungeons/new.md) |", readme)
            self.assertIn("| Other row | [Other](play/other.md) |", readme)
            self.assertIn("| Tail row | [Tail](play/tail.md) |", readme)
            manifest = (root / "docs/manifest.yaml").read_text(encoding="utf-8")
            self.assertIn("  - id: play-dungeons-new", manifest)
            self.assertNotIn("play-dungeons-old", manifest)
            self.assertNotIn("  - id: stale", manifest)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| New Instance | 999 | `new_plan` | Test Boss (100), Final Boss (101) | Proven: full run, level 20, 2026-01-02 |", reference)
            self.assertIn("| Ref Instance | 1000 | `ref_plan` | Ref Boss (200) | Mapped (not live-checked) |", reference)
            self.assertNotIn("| Old | 1 |", reference)
            self.assertIn("Prose after the table.", reference)
            raids = (root / "docs/play/dungeons-and-raids.md").read_text(encoding="utf-8")
            self.assertIn("- [New](dungeons/new.md): one pull, proven at level 20.", raids)
            self.assertIn("Prose after the list.", raids)

            clean = run_tool(root, "--check")
            self.assertEqual(clean.returncode, 0, clean.stdout)

            (root / "docs/play/dungeon-reference.md").write_text(
                reference.replace("Test Boss (100)", "Hand Edit (100)"), encoding="utf-8")
            stale = run_tool(root, "--check")
            self.assertNotEqual(stale.returncode, 0, stale.stdout)
            self.assertIn("stale: docs/play/dungeon-reference.md", stale.stdout)

            restored = run_tool(root)
            self.assertEqual(restored.returncode, 0, restored.stdout)
            self.assertIn("Test Boss (100)",
                          (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8"))

            guide = root / "docs/play/dungeons/new.md"
            guide.write_text(guide.read_text(encoding="utf-8").replace("map: 999", "map: 998"),
                             encoding="utf-8")
            mismatch = run_tool(root)
            self.assertNotEqual(mismatch.returncode, 0, mismatch.stdout)
            self.assertIn("new_plan", mismatch.stdout)
            self.assertIn("map", mismatch.stdout)

    def test_concurrent_save_during_render_is_not_overwritten(self):
        sys.path.insert(0, str(REPO / "tools"))
        import gen_docs_lists
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            original_render = gen_docs_lists.render_documents

            def render_then_save(path, *args):
                result = original_render(path, *args)
                readme = root / "docs/README.md"
                readme.write_text(readme.read_text(encoding="utf-8") + "\nSaved while rendering.\n",
                                  encoding="utf-8")
                return result

            stderr = io.StringIO()
            with mock.patch.object(gen_docs_lists, "render_documents", render_then_save):
                with contextlib.redirect_stderr(stderr):
                    rc = gen_docs_lists.main(["--root", str(root)])
            self.assertNotEqual(rc, 0)
            self.assertIn("changed while rendering", stderr.getvalue())
            readme = (root / "docs/README.md").read_text(encoding="utf-8")
            self.assertIn("Saved while rendering.", readme)
            self.assertIn("| Run Old with a bot party |", readme)
            self.assertNotIn("New Instance", readme)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Old | 1 |", reference)
            self.assertNotIn("Test Boss (100)", reference)

    def test_concurrent_save_before_later_document_write_is_not_overwritten(self):
        sys.path.insert(0, str(REPO / "tools"))
        import gen_docs_lists
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            original_write_text = Path.write_text
            injected = []

            def write_then_save(path, data, *args, **kwargs):
                result = original_write_text(path, data, *args, **kwargs)
                if path == root / "docs/README.md" and not injected:
                    injected.append(True)
                    reference = root / "docs/play/dungeon-reference.md"
                    original_write_text(reference, reference.read_text(encoding="utf-8")
                                        + "\nSaved during first write.\n", encoding="utf-8")
                return result

            stderr = io.StringIO()
            with mock.patch.object(Path, "write_text", new=write_then_save):
                with contextlib.redirect_stderr(stderr):
                    rc = gen_docs_lists.main(["--root", str(root)])
            self.assertNotEqual(rc, 0)
            self.assertIn("changed while rendering", stderr.getvalue())
            self.assertIn("dungeon-reference.md", stderr.getvalue())
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("Saved during first write.", reference)
            self.assertIn("| Old | 1 |", reference)
            self.assertNotIn("Test Boss (100)", reference)

    def test_later_plan_metadata_migrations_update_reference(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            ref = root / "forever/data/plans/reference/ref_plan.json"
            data = json.loads(ref.read_text(encoding="utf-8"))
            data["map"] = 1001
            ref.write_text(json.dumps(data), encoding="utf-8")
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "UPDATE `ai_dungeon_plan` SET `map` = 1001, `comment` = 'plan v2, draft' "
                "WHERE `plan` = 'ref_plan';\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertEqual(result.returncode, 0, result.stdout)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Ref Instance | 1001 | `ref_plan` | Ref Boss (200) | Draft (not live-checked) |",
                          reference)

    def test_unsupported_plan_metadata_update_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "UPDATE `ai_dungeon_plan` SET `map` = 1001 WHERE `map` = 1000;\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("cannot apply plan metadata", result.stdout)

    def test_unscoped_step_migration_is_not_skipped(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_all_plans.sql").write_text(
                "UPDATE `ai_dungeon_step` SET `entry` = 999 WHERE `kind` = 'boss';\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("cannot apply", result.stdout)

    def test_reference_entry_requires_a_map_matching_sql(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            path = root / "forever/data/plans/reference/ref_plan.json"
            data = json.loads(path.read_text(encoding="utf-8"))
            del data["map"]
            path.write_text(json.dumps(data), encoding="utf-8")
            missing = run_tool(root)
            self.assertNotEqual(missing.returncode, 0, missing.stdout)
            self.assertIn("missing map", missing.stdout)
            self.assertIn("ref_plan.json", missing.stdout)
            data["map"] = 1001
            path.write_text(json.dumps(data), encoding="utf-8")
            wrong = run_tool(root)
            self.assertNotEqual(wrong.returncode, 0, wrong.stdout)
            self.assertIn("map 1001", wrong.stdout)
            self.assertIn("1000", wrong.stdout)

    def test_reference_group_must_be_dungeon_or_raid(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            path = root / "forever/data/plans/reference/ref_plan.json"
            data = json.loads(path.read_text(encoding="utf-8"))
            data["group"] = "dungeons"
            path.write_text(json.dumps(data), encoding="utf-8")
            result = run_tool(root)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("unknown group", result.stdout)
            self.assertIn("ref_plan.json", result.stdout)

    def test_boss_override_must_match_plan_boss_steps(self):
        for override, ok in (
            ('"Test Boss (100)"', False),
            ('"Final Boss (101), Test Boss (100)"', False),
            ('"Test Boss (100), Final Boss (101); both in order"', True),
            ('"Test Boss (100), Final Boss (101, 102 second add)"', True),
            ('"Test Boss (100, 999), Final Boss (101)"', False),
        ):
            with self.subTest(override=override), tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
                root = Path(name)
                self.make_fixture(root)
                guide = root / "docs/play/dungeons/new.md"
                text = guide.read_text(encoding="utf-8").replace(
                    'guide_blurb: "one pull, proven at level 20"\n',
                    'guide_blurb: "one pull, proven at level 20"\nreference_bosses: %s\n' % override,
                )
                guide.write_text(text, encoding="utf-8")
                result = run_tool(root)
                if ok:
                    self.assertEqual(result.returncode, 0, result.stdout)
                    reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
                    self.assertIn(override.strip('"'), reference)
                else:
                    self.assertNotEqual(result.returncode, 0, result.stdout)
                    self.assertIn("bosses override", result.stdout)

    def test_all_plan_rows_in_one_definition_file_are_read(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            sql = root / "forever/sql/world/2026_01_01_01_tortoisebots_plan_ref_plan.sql"
            sql.write_text(
                "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `comment`) VALUES\n"
                "('ref_plan', 1000, 'plan v1, mapped'),\n"
                "('other_plan', 1002, 'plan v1, mapped');\n"
                "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `entries`, `comment`) VALUES\n"
                "('ref_plan', 0, 0, 'boss', 200, '', 'boss'),\n"
                "('other_plan', 0, 0, 'boss', 201, '', 'boss');\n",
                encoding="utf-8")
            (root / "forever/data/plans/reference/other_plan.json").write_text(json.dumps({
                "plan": "other_plan",
                "name": "Other Instance",
                "group": "dungeon",
                "order": 3,
                "map": 1002,
            }, indent=2) + "\n", encoding="utf-8")
            names = root / "data/boss/names.json"
            data = json.loads(names.read_text(encoding="utf-8"))
            data["creatures"]["201"] = {"name": "Other Boss"}
            names.write_text(json.dumps(data), encoding="utf-8")
            result = run_tool(root)
            self.assertEqual(result.returncode, 0, result.stdout)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Other Instance | 1002 | `other_plan` | Other Boss (201) | Mapped (not live-checked) |",
                          reference)

    def test_unreadable_plan_definition_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_tortoisebots_plan_one_line.sql").write_text(
                "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `comment`) VALUES "
                "('one_line', 1002, 'plan v1, mapped');\n"
                "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `entries`, `comment`) VALUES\n"
                "('one_line', 0, 0, 'boss', 200, '', 'boss');\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("cannot read plan definition", result.stdout)

    def test_rolled_back_plan_metadata_update_is_not_applied(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "START TRANSACTION;\n"
                "UPDATE `ai_dungeon_plan` SET `comment` = 'plan v1, live-checked' "
                "WHERE `plan` = 'ref_plan';\n"
                "ROLLBACK;\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertEqual(result.returncode, 0, result.stdout)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Ref Instance | 1000 | `ref_plan` | Ref Boss (200) | Mapped (not live-checked) |",
                          reference)

    def test_committed_plan_metadata_update_is_applied(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "START TRANSACTION;\n"
                "UPDATE `ai_dungeon_plan` SET `comment` = 'plan v1, live-checked' "
                "WHERE `plan` = 'ref_plan';\n"
                "COMMIT;\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertEqual(result.returncode, 0, result.stdout)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Ref Instance | 1000 | `ref_plan` | Ref Boss (200) | Live-checked |",
                          reference)

    def test_plan_metadata_update_in_base_file_is_replayed(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            ref = root / "forever/data/plans/reference/ref_plan.json"
            data = json.loads(ref.read_text(encoding="utf-8"))
            data["map"] = 1001
            ref.write_text(json.dumps(data), encoding="utf-8")
            sql = root / "forever/sql/world/2026_01_01_01_tortoisebots_plan_ref_plan.sql"
            sql.write_text(
                "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `comment`) VALUES\n"
                "('ref_plan', 1000, 'plan v1, mapped');\n"
                "UPDATE `ai_dungeon_plan` SET `map` = 1001, `comment` = 'plan v2, draft' "
                "WHERE `plan` = 'ref_plan';\n"
                "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `entries`, `comment`) VALUES\n"
                "('ref_plan', 0, 0, 'boss', 200, '', 'boss');\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertEqual(result.returncode, 0, result.stdout)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Ref Instance | 1001 | `ref_plan` | Ref Boss (200) | Draft (not live-checked) |",
                          reference)

    def test_metadata_guards_normalize_quoted_numbers(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "UPDATE `ai_dungeon_plan` SET `comment` = 'plan v1, live-checked' "
                "WHERE `plan` = 'ref_plan' AND `map` = '1000';\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertEqual(result.returncode, 0, result.stdout)
            reference = (root / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
            self.assertIn("| Ref Instance | 1000 | `ref_plan` | Ref Boss (200) | Live-checked |",
                          reference)

    def test_metadata_delete_guard_normalizes_quoted_numbers(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "DELETE FROM `ai_dungeon_plan` WHERE `plan` = 'ref_plan' AND `map` = '1000';\n",
                encoding="utf-8")
            result = run_tool(root)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("cannot apply plan row deletion", result.stdout)

    def test_plan_rows_shipped_uses_effective_map_after_metadata_migrations(self):
        sys.path.insert(0, str(REPO / "forever/tools"))
        import test_plan_rows_forever as plan_rows
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
            self.make_fixture(root)
            (root / "forever/sql/world/2026_01_02_00_plan_metadata.sql").write_text(
                "UPDATE `ai_dungeon_plan` SET `map` = 1001 WHERE `plan` = 'ref_plan';\n",
                encoding="utf-8")
            with mock.patch.object(plan_rows, "ROOT", str(root / "forever")):
                maps = plan_rows.shipped()
            self.assertEqual(maps["ref_plan"][1], 1001)

    def test_manifest_summary_is_yaml_safe(self):
        for summary in ("The route for pull #7", "`code` summary", "yes", "true"):
            with self.subTest(summary=summary), tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
                root = Path(name)
                self.make_fixture(root, guide_summary=summary)
                result = run_tool(root)
                self.assertEqual(result.returncode, 0, result.stdout)
                manifest = yaml.safe_load((root / "docs/manifest.yaml").read_text(encoding="utf-8"))
                entries = [node for node in manifest["nodes"] if node.get("id") == "play-dungeons-new"]
                self.assertEqual(len(entries), 1)
                self.assertEqual(entries[0]["summary"], summary)


if __name__ == "__main__":
    unittest.main()
