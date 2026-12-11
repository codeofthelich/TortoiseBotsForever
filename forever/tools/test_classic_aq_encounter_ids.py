"""Pin classic AQ encounter indices; optionally verify the core checkout header too.

TBF_CORE_AQ_HEADER=/path/to/classic_temple_of_ahnqiraj.h python3 this_file.py
Source: Karrz1/TrinityCore, forever/PINNED_CORE, src/server/scripts/Custom/Classic/
instances/temple_of_ahnqiraj/classic_temple_of_ahnqiraj.h:48-49.
"""
import os
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
CORE = '23275285f8e65fe69f33774242d3228e76f9ae0c'
IDS = {'TYPE_VISCIDUS': 7, 'TYPE_OURO': 8}

class ClassicEncounterIds(unittest.TestCase):
    def test_core_pin_requires_reverification_when_changed(self):
        self.assertEqual((ROOT/'forever/PINNED_CORE').read_text().strip(), CORE,
                         'Reverify the classic AQ header indices for the new core pin')

    def test_glob_guard_uses_viscidus_not_ouro(self):
        source = (ROOT/'forever/src/slice/SliceBossTactics.cpp').read_text()
        value = int(re.search(r'kViscidusEncounterType\s*=\s*(\d+)', source)[1])
        self.assertEqual(value, IDS['TYPE_VISCIDUS'])
        self.assertNotEqual(value, IDS['TYPE_OURO'])
        body = source.split('bool ViscidusEncounterActive(', 1)[1].split('\n}', 1)[0]
        self.assertIn('GetData(kViscidusEncounterType)==IN_PROGRESS', body)

    @unittest.skipUnless(os.environ.get('TBF_CORE_AQ_HEADER'), 'Set TBF_CORE_AQ_HEADER to check the core header')
    def test_actual_core_header_agrees(self):
        source = pathlib.Path(os.environ['TBF_CORE_AQ_HEADER']).read_text()
        for name, value in IDS.items():
            self.assertEqual(int(re.search(name+r'\s*=\s*(\d+)', source)[1]), value)

if __name__ == '__main__':
    unittest.main()
