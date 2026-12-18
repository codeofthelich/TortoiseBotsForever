#!/usr/bin/env python3
"""Checks tools/gen_docs_lists.py against the repository and a small throwaway fixture."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
TOOL = REPO / "tools" / "gen_docs_lists.py"


def run_tool(root, *extra):
    return subprocess.run(
        [sys.executable, str(TOOL), "--root", str(root), *extra],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
    )


class DocsListsTest(unittest.TestCase):
    def test_committed_docs_lists_are_current(self):
        result = run_tool(REPO, "--check")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("up to date", result.stdout)
        reference = (REPO / "docs/play/dungeon-reference.md").read_text(encoding="utf-8")
        self.assertIn("Darkmaster Gandling (1853)", reference)

    def test_rewrites_blocks_and_check_fails_when_stale(self):
        with tempfile.TemporaryDirectory(prefix="tbf-docs-lists-") as name:
            root = Path(name)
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
                "summary: The new guide.\n"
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
            (root / "forever/sql/world").mkdir(parents=True)
            (root / "forever/sql/world/2026_01_01_00_plan.sql").write_text(
                "INSERT INTO `ai_dungeon_plan` (`plan`, `map`, `comment`) VALUES\n"
                "('new_plan', 999, 'plan v1, draft (not live-checked)');\n"
                "INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `entries`, `comment`) VALUES\n"
                "('new_plan', 0, 0, 'boss', 100, '', 'boss'),\n"
                "('new_plan', 0, 1, 'boss', 101, '', 'final encounter');\n",
                encoding="utf-8")
            (root / "data/boss").mkdir(parents=True)
            (root / "data/boss/names.json").write_text(json.dumps({
                "creatures": {"100": {"name": "Test Boss"}, "101": {"name": "Final Boss"}},
            }), encoding="utf-8")
            (root / "data/boss/boss_abilities.csv").write_text(
                "map,boss,row,key,a,b,c,d,source\n", encoding="utf-8")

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


if __name__ == "__main__":
    unittest.main()
