"""Reject unsafe RAM map probes before staging firmware; never access a device."""
import argparse
import copy
import importlib.util
from pathlib import Path
import struct
import unittest

HERE = Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


stage = load('stage', HERE/'stage-uefi.py')
soc = load('soc', HERE.parents[1]/'tools/soc-args.py')
parser = argparse.ArgumentParser()
parser.add_argument('--workspace', type=Path, required=True)
args, remaining = parser.parse_known_args()
root = args.workspace
nodes = soc.nodes_of((root/'device-info/memory-audit-v21/device-tree.dtb').read_bytes())
iomem = (root/'device-info/memory-audit-v21/iomem.txt').read_text()


class MapProbe(unittest.TestCase):
    def test_actual_candidate_is_not_allocator_memory(self):
        probe = stage.add_ram_map_probe([], nodes, iomem)[0]
        self.assertEqual((probe['address'], probe['bytes']), (0x900000000, 0x40000000))
        self.assertEqual(probe['hob'], 'NoHob')
        self.assertNotEqual(probe['resource_type'], 0)  # SYS_MEM emits allocation HOB even with NoHob
        self.assertEqual(probe['memory_type'], 0)

    def test_second_reserved_tuple_is_checked(self):
        changed = copy.deepcopy(nodes)
        changed['/reserved-memory/regression'] = {'reg': struct.pack('>4Q', 0x1000, 0x1000, 0x901000000, 0x1000)}
        with self.assertRaisesRegex(ValueError, 'FDT reservation'):
            stage.add_ram_map_probe([], changed, iomem)

    def test_nested_android_reservation_is_checked(self):
        with self.assertRaisesRegex(ValueError, 'Android resource'):
            stage.add_ram_map_probe([], nodes, iomem+'  901000000-901000fff : reserved\n')

    def test_native_overlap_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'native UEFI map'):
            stage.add_ram_map_probe([dict(address=0x900000000, bytes=0x1000)], nodes, iomem)

    def test_missing_android_bank_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'outside Android'):
            stage.add_ram_map_probe([], nodes, '1000-1fff : System RAM\n')

    def test_missing_fdt_bank_is_rejected(self):
        changed = copy.deepcopy(nodes)
        for props in changed.values():
            if props.get('device_type') == b'memory\0': props['reg'] = struct.pack('>2Q', 0x1000, 0x1000)
        with self.assertRaisesRegex(ValueError, 'outside FDT'):
            stage.add_ram_map_probe([], changed, iomem)


if __name__ == '__main__': unittest.main(argv=[__file__]+remaining)
