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
p=argparse.ArgumentParser();p.add_argument('--workspace',type=Path,required=True);args,rest=p.parse_known_args()
root=args.workspace
stage=load('stage',HERE/'stage-uefi.py');soc=load('soc',HERE.parents[1]/'tools/soc-args.py')
verify=load('verify',HERE/'verify-stage1-dispatch.py');inspect=load('inspect',HERE/'inspect-kernel.py')
nodes=soc.nodes_of((root/'device-info/memory-audit-v33/device-tree.dtb').read_bytes())
iomem=(root/'device-info/memory-audit-v33/iomem.txt').read_text()
regions=stage.memory_regions(json.loads((root/'device-info/xbl-config-layout.json').read_text()),nodes)
class Expanded(unittest.TestCase):
    def test_candidate_not_advertised_to_allocators(self):
        r=stage.add_ram_map_probe(regions,nodes,iomem,0x180000000)[-1]
        self.assertEqual((r['address'],r['bytes'],r['hob'],r['resource_type'],r['memory_type']), (0x900000000,0x180000000,'NoHob',5,0))
    def test_reservation_beyond_old_window_is_rejected(self):
        n=copy.deepcopy(nodes);n['/reserved-memory/test-expanded']={'reg':struct.pack('>2Q',0xA40000000,4096)}
        with self.assertRaisesRegex(ValueError,'FDT reservation'): stage.add_ram_map_probe(regions,n,iomem,0x180000000)
    def test_android_resource_beyond_old_window_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'Android resource'):
            stage.add_ram_map_probe(regions,nodes,iomem+'a40000000-a40000fff : reserved'+chr(10),0x180000000)
    def test_unreviewed_size_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'Unsupported RAM'):stage.add_ram_map_probe(regions,nodes,iomem,0x100000000)
    def test_gap_between_fdt_banks_is_rejected(self):
        n=copy.deepcopy(nodes);found=False
        for props in n.values():
            if props.get('device_type') != b'memory\0': continue
            raw=bytearray(props.get('reg',b''))
            for at in range(0,len(raw),16):
                base,size=struct.unpack_from('>2Q',raw,at)
                if base==0x980000000:
                    struct.pack_into('>2Q',raw,at,base+4096,size-4096);found=True
            props['reg']=bytes(raw)
        self.assertTrue(found)
        with self.assertRaisesRegex(ValueError,'outside FDT memory'):stage.add_ram_map_probe(regions,n,iomem,0x180000000)
    def test_new_abi_requires_explicit_profile(self):
        image=(root/'build-env/artifacts/ace6-expanded-loader-v1/ace6-early-loader.efi').read_bytes()
        self.assertEqual(verify.verify_window_stamp(image,True)['abi_version'],3)
        with self.assertRaises(ValueError):verify.verify_window_stamp(image)
    def test_previous_abi_remains_separate(self):
        image=(root/'build-env/artifacts/ace6-high-loader-v2/ace6-early-loader.efi').read_bytes()
        self.assertEqual(verify.verify_window_stamp(image)['abi_version'],2)
        with self.assertRaises(ValueError):verify.verify_window_stamp(image,True)
    def test_static_fit_does_not_claim_hardware_allocation(self):
        layout={'allocation_hardware_tested':False,'payload':{'start':'0xc0000000','bytes':'0x4000000'},'kernel':{'start':'0x900000000','bytes':'0x180000000','end_exclusive':'0xa80000000'}}
        kernel=(root/'build-env/artifacts/xnu-ace6-fb-v2/hakios-kernel').read_bytes()
        with self.assertRaisesRegex(ValueError,'not passed allocation'):inspect.inspect(kernel,layout)
        self.assertFalse(inspect.inspect(kernel,layout,allow_unqualified=True)['allocation_hardware_tested'])
if __name__=='__main__':unittest.main(argv=[__file__]+rest)
