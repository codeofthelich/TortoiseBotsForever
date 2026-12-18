#!/usr/bin/env python3
"""Duplicate SQL filenames in the module folders are refused by the update preflight."""
import importlib.util
import os
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
_spec = importlib.util.spec_from_file_location(
    "module_update_preflight", os.path.join(ROOT, "tools", "module_update_preflight.py"))
PREFLIGHT = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(PREFLIGHT)


class FakeCursor:
    """Answers the updates_include query, then claims nothing is applied yet."""

    def __init__(self):
        self.queries = 0

    def execute(self, sql):
        self.queries += 1

    def fetchall(self):
        if self.queries == 1:
            return [("$/sql/tortoisebots/world", "RELEASED")]
        return []


class DuplicateSqlRefusal(unittest.TestCase):
    def test_duplicate_filenames_are_refused(self):
        files = [("a/dup.sql", "dup.sql", b"select 1"), ("b/dup.sql", "dup.sql", b"select 2")]
        status, detail = PREFLIGHT.read_status(FakeCursor(), "world", dict(PREFLIGHT.UPDATER_DEFAULTS), files=files)
        self.assertEqual(status, "unknown")
        self.assertIn("duplicate SQL filename(s) dup.sql", detail[0])

    def test_unique_filenames_still_report_pending(self):
        files = [("a/one.sql", "one.sql", b"select 1")]
        status, detail = PREFLIGHT.read_status(FakeCursor(), "world", dict(PREFLIGHT.UPDATER_DEFAULTS), files=files)
        self.assertEqual(status, "pending")
        self.assertIn("one.sql", detail[0])


if __name__ == "__main__":
    unittest.main()
