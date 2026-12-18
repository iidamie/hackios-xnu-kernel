"""Regression checks for the measured payload conflict and malformed firmware."""
import importlib.util
from pathlib import Path
import unittest

HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('ace6_preflight',HERE/'preflight.py')
module=importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class MemoryRanges(unittest.TestCase):
    def test_measured_trust_ui_conflict(self):
        self.assertTrue(module.overlaps(0xf0000000,0x4000000,0xf3800000,0x4400000))

    def test_adjacent_regions_are_not_overlaps(self):
        self.assertFalse(module.overlaps(0xf0000000,0x4000000,0xf4000000,0x100000))
        self.assertFalse(module.overlaps(0xf0000000,0,0xf0000000,0x100000))

    def test_rejects_truncated_elf(self):
        with self.assertRaises(ValueError): module.elf_segments(b'\x7fELF\x02\x01')


if __name__=='__main__': unittest.main()
