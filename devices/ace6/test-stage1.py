"""Integration regressions for the actual measured layout and generated image."""
import argparse
import copy
import gzip
import importlib.util
import json
from pathlib import Path
import struct
import unittest

HERE=Path(__file__).resolve().parent
def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module
stage=load('stage_uefi',HERE/'stage-uefi.py')
package=load('package_uefi',HERE/'package-stage1.py')
dispatch=load('dispatch_uefi',HERE/'verify-stage1-dispatch.py')
soc=load('soc_args',HERE.parents[1]/'tools/soc-args.py')
parser=argparse.ArgumentParser()
parser.add_argument('--workspace',type=Path,required=True)
parser.add_argument('--artifacts',type=Path,help='Versioned firmware artifacts directory')
parser.add_argument('--check-dispatch',action='store_true',help='Require the corrected PCD bootstrap in this FD')
parser.add_argument('--early-loader',type=Path)
parser.add_argument('--early-payload',type=Path)
parser.add_argument('--checkpoint',type=int)
parser.add_argument('--fdt',type=Path,help='Explicit private FDT for a newer diagnostic')
parser.add_argument('--high-ram',action='store_true')
parser.add_argument('--expanded-ram',action='store_true')
parser.add_argument('--ram-root',action='store_true')
args,remaining=parser.parse_known_args()
root=args.workspace
artifacts=args.artifacts or root/'build-env/artifacts'
layout=json.loads((root/'device-info/xbl-config-layout.json').read_text())
nodes=soc.nodes_of((args.fdt or root/'device-info/device-tree.dtb').read_bytes())
image=(artifacts/'ace6-stage1-ramboot.img').read_bytes()
shim=(artifacts/'ace6-stage1-ramboot-packaging/BootShim.bin').read_bytes()
fd=(artifacts/'ace6-stage1.fd').read_bytes()
dtb=(args.fdt or root/'device-info/device-tree.dtb').read_bytes()

def repack(new_shim,new_fd):
    kernel=gzip.compress(new_shim+new_fd,mtime=0)+dtb
    header=bytearray(image[:4096]);struct.pack_into('<I',header,8,len(kernel))
    return bytes(header)+kernel+bytes(package.align(len(kernel))-len(kernel))

class StageOne(unittest.TestCase):
    def test_high_window_stamp_rejects_wrong_geometry_and_abi(self):
        stamp=struct.pack('<5Q',0x314E495736454341,0x900000000,0x940000000,0x3248434E554C3641,2)
        self.assertEqual(dispatch.verify_window_stamp(stamp)['abi_version'],2)
        for offset in (8,16,24,32):
            changed=bytearray(stamp);changed[offset]^=1
            with self.assertRaisesRegex(ValueError,'geometry or ABI'):
                dispatch.verify_window_stamp(bytes(changed))
        with self.assertRaisesRegex(ValueError,'geometry or ABI'):
            dispatch.verify_window_stamp(stamp+stamp)

    @unittest.skipUnless(args.check_dispatch,'Old diagnostic images lack the corrected APRIORI bootstrap')
    def test_actual_fd_dispatch_reaches_diagnostic(self):
        result=dispatch.verify(fd,args.early_loader.read_bytes() if args.early_loader else None,
                               args.early_payload.read_bytes() if args.early_payload else None,args.checkpoint,args.high_ram,args.expanded_ram,args.ram_root)
        self.assertEqual(result['executable_modules'],6)
        self.assertEqual(result['dispatch_order'][0],str(dispatch.PCD))
        self.assertEqual(result['dispatch_order'][-1],str(dispatch.DIAG))
        if args.checkpoint is not None:self.assertEqual(result['launch_checkpoint'],args.checkpoint)

    @unittest.skipUnless(args.checkpoint is not None,'Compiled launch stamp applies only to new launcher builds')
    def test_stale_compiled_checkpoint_is_rejected(self):
        compiled=b'prefixACE6TGT1'+struct.pack('<Q',21)+b'suffix'
        with self.assertRaisesRegex(ValueError,'Compiled checkpoint 21 differs'):
            dispatch.verify_launch_stamp(compiled,60)

    def test_actual_heap_is_clipped_before_hwfence(self):
        regions=stage.memory_regions(layout,nodes)
        heap=next(x for x in regions if x['name']=='DXE_Heap')
        self.assertEqual(heap['native_bytes'],0x19ca0000)
        self.assertEqual(heap['bytes'],0x16ac3000)
        self.assertEqual(heap['address']+heap['bytes'],0xd4e23000)

    def test_second_reserved_tuple_is_not_ignored(self):
        changed=copy.deepcopy(nodes)
        changed['/reserved-memory/regression']={'reg':struct.pack('>4Q',0x1000,0x1000,0xbe361000,0x1000)}
        with self.assertRaisesRegex(ValueError,'overlaps runtime reservation'):
            stage.memory_regions(layout,changed)

    def test_overlap_in_native_fd_map_is_rejected(self):
        changed=copy.deepcopy(layout)
        region=next(x for x in changed['memory_nodes'] if x['properties'].get('mem-label',{}).get('ascii')=='UEFI_FD_Reserved')
        region['properties']['reg']['hex']=struct.pack('>2Q',0xa7200000,0x200000).hex()
        with self.assertRaisesRegex(ValueError,'Overlapping UEFI descriptors'):
            stage.memory_regions(changed,nodes)

    def test_actual_image_roundtrip(self):
        result=package.verify(image,shim,fd,dtb)
        self.assertTrue(result['structural_verification_passed'])
        self.assertFalse(result['hardware_tested'])
        self.assertEqual(result['uncompressed_bytes'],len(shim)+0x400000)

    def test_truncated_image_is_rejected(self):
        with self.assertRaises(ValueError):package.verify(image[:-1],shim,fd,dtb)

    def test_reserved_header_field_is_rejected(self):
        changed=bytearray(image);changed[24]=1
        with self.assertRaisesRegex(ValueError,'reserved fields'):package.verify(bytes(changed),shim,fd,dtb)

    def test_corrupted_dtb_is_rejected(self):
        changed=bytearray(image);at=changed.find(dtb)
        self.assertGreater(at,4096);changed[at]^=1
        with self.assertRaisesRegex(ValueError,'Appended DTB'):package.verify(bytes(changed),shim,fd,dtb)

    def test_shim_size_must_include_shim(self):
        changed=bytearray(shim);struct.pack_into('<Q',changed,16,len(fd))
        with self.assertRaisesRegex(ValueError,'must include the shim'):
            package.verify(repack(bytes(changed),fd),bytes(changed),fd,dtb)

    def test_fv_header_corruption_is_rejected(self):
        changed=bytearray(fd);changed[16]^=1
        with self.assertRaisesRegex(ValueError,'firmware-volume checksum'):
            package.verify(repack(shim,bytes(changed)),shim,bytes(changed),dtb)

if __name__=='__main__':unittest.main(argv=[__file__]+remaining)
