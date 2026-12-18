import argparse
import copy
import importlib.util
import json
from pathlib import Path
import struct
import unittest
HERE=Path(__file__).resolve().parent
def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
stage=load('stage',HERE/'stage-uefi.py');soc=load('soc',HERE.parents[1]/'tools/soc-args.py')
p=argparse.ArgumentParser();p.add_argument('--workspace',type=Path,required=True);args,remaining=p.parse_known_args()
facts=json.loads((HERE/'touch-hardware.json').read_text())
nodes=soc.nodes_of((args.workspace/'device-info/touch-audit-v31/device-tree.dtb').read_bytes())
layout=json.loads((args.workspace/'device-info/xbl-config-layout.json').read_text())
class TouchState(unittest.TestCase):
    def test_actual_mapping_is_mmio_only_and_within_page_padding(self):
        regions=stage.memory_regions(layout,nodes);new=stage.add_touch_state_region(regions,nodes,facts)[-1]
        self.assertEqual((new['address'],new['bytes'],new['memory_type']),(0x100000,0x1f5000,11))
        self.assertEqual(new['cache'],'NS_DEVICE')
    def test_disabled_real_hbp_node_is_rejected(self):
        changed=copy.deepcopy(nodes);changed[facts['device_node']]['status']=b'disabled\0'
        with self.assertRaisesRegex(ValueError,'active HBP'):stage.add_touch_state_region([],changed,facts)
    def test_reference_phone_gpio_layout_is_rejected(self):
        changed=copy.deepcopy(facts);changed['tlmm_gpio_register_offset']='0x0'
        with self.assertRaisesRegex(ValueError,'compiled probe geometry'):stage.add_touch_state_region([],nodes,changed)
    def test_native_overlap_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'overlaps native'):
            stage.add_touch_state_region([dict(address=0x100000,bytes=4096)],nodes,facts)
    def test_second_reserved_tuple_is_rejected(self):
        changed=copy.deepcopy(nodes);changed['/reserved-memory/regression']={'reg':struct.pack('>4Q',0x90000000,4096,0x118000,4096)}
        with self.assertRaisesRegex(ValueError,'reservation'):stage.add_touch_state_region([],changed,facts)
if __name__=='__main__':unittest.main(argv=[__file__]+remaining)
