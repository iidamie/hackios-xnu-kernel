"""Bounds regressions for the actual Ace 6 early-test kernel artifact."""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
import struct
import unittest
HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('kernel_inspector',HERE/'inspect-kernel.py')
inspector=importlib.util.module_from_spec(spec);spec.loader.exec_module(inspector)
parser=argparse.ArgumentParser()
parser.add_argument('--workspace',type=Path,required=True)
parser.add_argument('--kernel',type=Path,help='Also exercise bounds regressions on a newer private kernel')
args,remaining=parser.parse_known_args()
blob=(args.kernel or args.workspace/'build-env/artifacts/xnu-ace6-early/hakios-kernel').read_bytes()
layout=json.loads((args.workspace/'build-env/artifacts/v4/handoff-allocation-result.json').read_text())

def command_offset(kind):
    at=32
    for i in range(struct.unpack_from('<I',blob,16)[0]):
        command,size=struct.unpack_from('<II',blob,at)
        if command==kind:return at
        at+=size
    raise AssertionError('Missing fixture command')

class KernelBounds(unittest.TestCase):
    def test_actual_kernel_fits_allocation_tested_window(self):
        result=inspector.inspect(blob,layout)
        self.assertTrue(result['fits_early_test_window'])
        self.assertFalse(result['hardware_boot_tested'])
        if not args.kernel:
            self.assertEqual(result['entry_physical'],'0xc741a4a8')
        else:
            self.assertGreaterEqual(int(result['entry_physical'],0),0xc7000000)
            self.assertLess(int(result['entry_physical'],0),0xd4000000)

    def test_truncated_commands_rejected(self):
        with self.assertRaisesRegex(ValueError,'command bounds'):inspector.inspect(blob[:128],layout)

    def test_segment_file_bounds_rejected(self):
        changed=bytearray(blob)
        struct.pack_into('<Q',changed,command_offset(0x19)+40,len(blob)+1)
        with self.assertRaisesRegex(ValueError,'segment bounds'):inspector.inspect(changed,layout)

    def test_entry_outside_executable_segment_rejected(self):
        changed=bytearray(blob)
        struct.pack_into('<Q',changed,command_offset(5)+16+32*8,0)
        with self.assertRaisesRegex(ValueError,'Entry not in executable'):inspector.inspect(changed,layout)

    def test_insufficient_working_ram_rejected(self):
        changed=copy.deepcopy(layout)
        changed['kernel'].update(bytes='0x08000000',end_exclusive='0xcc000000')
        with self.assertRaisesRegex(ValueError,'do not fit'):inspector.inspect(blob,changed)

    def test_unqualified_allocation_rejected(self):
        changed=copy.deepcopy(layout);changed['allocation_hardware_tested']=False
        with self.assertRaisesRegex(ValueError,'allocation test'):inspector.inspect(blob,changed)

    def test_payload_overlap_rejected(self):
        changed=copy.deepcopy(layout);changed['payload']['start']='0xc4000000'
        with self.assertRaisesRegex(ValueError,'overlaps payload'):inspector.inspect(blob,changed)

if __name__=='__main__':unittest.main(argv=[__file__]+remaining)
