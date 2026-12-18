#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic malformed-image checks; vendor bytes are optional runtime inputs."""
import struct
import unittest
from zap_load_plan import InvalidZap, plan_zap


def image():
    b = bytearray(12088)
    struct.pack_into("<16sHHIIIIIHHHHHH", b, 0, b"\x7fELF\x01\x01\x01" + bytes(9),
                     2, 40, 1, 4096, 52, 0, 0, 52, 32, 3, 0, 0, 0)
    headers = [(0, 0, 0, 0, 148, 0, 7 << 24, 0),
               (1, 4096, 4096, 4096, 948, 948, (1 << 27) | 7, 0x100000),
               (0, 8192, 0, 0, 3896, 3896, 2 << 24, 4096)]
    for i, h in enumerate(headers):
        struct.pack_into("<8I", b, 52 + i * 32, *h)
    return b


class TestLoadPlan(unittest.TestCase):
    def test_large_signed_file_small_load(self):
        plan = plan_zap(image(), 0x9B09A000, 8192)
        self.assertEqual((plan["span"], plan["metadata_bytes"], plan["destination_phys"]),
                         (4096, 4044, 0x9B09A000))

    def test_malformed_images(self):
        variants = [(0, "<I", 0), (42, "<H", 31), (44, "<H", 65),
                    (52, "<I", 1), (52 + 2 * 32 + 24, "<I", 0),
                    (52 + 2 * 32 + 16, "<I", 5000), (52 + 32 + 16, "<I", 949),
                    (52 + 32 + 4, "<I", 12088), (52 + 32 + 12, "<I", 4097),
                    (52 + 32 + 20, "<I", 8193), (52 + 32 + 24, "<I", 7)]
        for offset, fmt, value in variants:
            with self.subTest(offset=offset, value=value):
                b = image()
                struct.pack_into(fmt, b, offset, value)
                with self.assertRaises(InvalidZap):
                    plan_zap(b, 0x9B09A000, 8192)
        for length in [0, 51, 147, 8192, 12087]:
            with self.subTest(length=length), self.assertRaises(InvalidZap):
                plan_zap(image()[:length], 0x9B09A000, 8192)

    def test_reserved_region_bounds(self):
        for region, length in [(0, 8192), (0x9B09A001, 8192), (0x9B09A000, 4095)]:
            with self.subTest(region=region, length=length), self.assertRaises(InvalidZap):
                plan_zap(image(), region, length)

    def test_absolute_segment(self):
        b = image()
        struct.pack_into("<I", b, 52 + 32 + 12, 0x9B09B000)
        struct.pack_into("<I", b, 52 + 32 + 24, 7)
        self.assertEqual(plan_zap(b, 0x9B09A000, 8192)["region_first"], 4096)
        with self.assertRaises(InvalidZap):
            plan_zap(b, 0x9B09A000, 8191)


if __name__ == "__main__":
    unittest.main()
