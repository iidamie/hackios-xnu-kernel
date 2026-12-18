"""Regressions using the actual photographed map and this device's FDT."""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
import unittest

HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('handoff',HERE/'plan-handoff.py')
handoff=importlib.util.module_from_spec(spec);spec.loader.exec_module(handoff)
parser=argparse.ArgumentParser()
parser.add_argument('--workspace',type=Path,required=True)
args,remaining=parser.parse_known_args()
screen=json.loads((args.workspace/'device-info/stage1-v3-screen.json').read_text())
facts=handoff.preflight.inspect(args.workspace/'device-info/device-tree.dtb',args.workspace/'images/uefi.img')

class Layout(unittest.TestCase):
    def test_actual_candidate_ranges_fit_together(self):
        result=handoff.plan(screen,facts)
        p,k=result['payload'],result['kernel']
        self.assertEqual(int(p['end_exclusive'],0),int(k['start'],0))
        self.assertEqual(k['mib'],256)
        self.assertFalse(result['allocation_hardware_tested'])
        self.assertFalse(result['kernel_handoff_tested'])
        self.assertEqual(result['free_bytes'],377090048)

    def test_wrong_fdt_is_rejected(self):
        changed=copy.deepcopy(screen);changed['runtime_fdt_sha256']='0'*64
        with self.assertRaisesRegex(ValueError,'provenance'):handoff.plan(changed,facts)

    def test_wrong_stride_is_rejected(self):
        changed=copy.deepcopy(screen);changed['framebuffer']['stride_pixels']=1280
        with self.assertRaisesRegex(ValueError,'geometry'):handoff.plan(changed,facts)

    def test_free_range_crossing_ram_bank_end_is_rejected(self):
        changed=copy.deepcopy(screen);changed['free_regions'][0]['pages']='0x20000'
        with self.assertRaisesRegex(ValueError,'outside runtime RAM'):handoff.plan(changed,facts)

    def test_runtime_reservation_cannot_be_advertised_free(self):
        changed=copy.deepcopy(facts)
        changed['reserved_memory'].append({'path':'regression','address':0xc0000000,'bytes':4096})
        with self.assertRaisesRegex(ValueError,'overlaps runtime reservation'):handoff.plan(screen,changed)

    def test_duplicate_free_descriptors_are_rejected(self):
        changed=copy.deepcopy(screen)
        changed['free_regions'][1]=copy.deepcopy(changed['free_regions'][0])
        with self.assertRaisesRegex(ValueError,'Overlapping free'):handoff.plan(changed,facts)

if __name__=='__main__':unittest.main(argv=[__file__]+remaining)
