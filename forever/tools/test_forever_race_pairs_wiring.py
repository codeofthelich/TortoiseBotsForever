"""Wiring test for the Forever race/class pair table (#1285).

The single source of truth is forever/data/forever-race-class-pairs.csv (the client's CharBaseInfo.db2, 56 rows).
ai/playerbot/policy/world/ForeverRacePairs.h must carry the same rows, in the same order, with no extra or missing pair.

Run: python3 -m unittest forever.tools.test_forever_race_pairs_wiring
"""
import csv
import io
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
CSV_PATH = ROOT / "forever" / "data" / "forever-race-class-pairs.csv"
HEADER = ROOT / "ai" / "playerbot" / "policy" / "world" / "ForeverRacePairs.h"
POLICY = ROOT / "ai" / "playerbot" / "policy" / "world" / "PoolCompositionPolicy.h"


def csv_pairs():
    text = "\n".join(line for line in CSV_PATH.read_text(encoding="utf-8").splitlines()
                     if line.strip() and not line.lstrip().startswith("#"))
    rows = list(csv.DictReader(io.StringIO(text)))
    return [(int(row["race_id"]), int(row["class_id"])) for row in rows]


def header_pairs(text):
    constants = {name: int(value) for name, value in re.findall(r"\b(Race\w+)\s*=\s*(\d+)\s*;", text)}
    constants.update({name: int(value) for name, value in re.findall(r"\b(Class\w+)\s*=\s*(\d+)\s*;", text)})
    m = re.search(r"kForeverRacePairs\[\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not m:
        raise AssertionError("ForeverRacePairs.h has no kForeverRacePairs table")
    body = m.group(1)
    pairs = []
    for race, klass in re.findall(r"\{\s*(\w+)\s*,\s*(\w+)\s*\}", body):
        if race not in constants or klass not in constants:
            raise AssertionError("unknown pair constant: %s/%s" % (race, klass))
        pairs.append((constants[race], constants[klass]))
    return pairs


class ForeverRacePairsWiring(unittest.TestCase):
    def test_header_and_csv_agree_row_for_row(self):
        expected = csv_pairs()
        text = HEADER.read_text(encoding="utf-8")
        got = header_pairs(text)
        self.assertEqual(len(expected), 56)
        self.assertEqual(got, expected)
        self.assertEqual(len(set(got)), len(got), "duplicate pair in the header")

    def test_policy_uses_the_table_not_a_hard_coded_mask(self):
        policy = POLICY.read_text(encoding="utf-8")
        self.assertIn('#include "ai/playerbot/policy/world/ForeverRacePairs.h"', policy)
        self.assertIn("IsForeverPair(", policy)
        self.assertNotIn("CensusClassMask", policy)
        self.assertNotIn("IsCensusPair", policy)
        self.assertNotIn("IsVanillaPair", policy)


if __name__ == "__main__":
    unittest.main()
