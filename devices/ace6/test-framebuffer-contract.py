"""Real-artifact guards for the bounded Ace6 framebuffer diagnostic."""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import sys
import unittest

HERE=Path(__file__).resolve().parent
def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module
stage=load('stage',HERE/'stage-uefi.py')
soc=load('soc',HERE.parents[1]/'tools/soc-args.py')
preflight=load('preflight',HERE/'preflight.py')
parser=argparse.ArgumentParser();parser.add_argument('--workspace',type=Path,required=True)
args,remaining=parser.parse_known_args();root=args.workspace
payload=(root/'build-env/ace6-framebuffer-v2.xnup').read_bytes()
inspection=json.loads((root/'build-env/artifacts/xnu-ace6-fb-v2/kernel-inspection.json').read_text())

class FramebufferContract(unittest.TestCase):
    def test_actual_kernel_payload_is_bound_to_inspection(self):
        self.assertEqual(stage.validate_framebuffer_kernel(payload,inspection),inspection['kernel_sha256'])

    def test_changed_kernel_is_rejected(self):
        changed=bytearray(payload);changed[8+24+128]^=1
        with self.assertRaisesRegex(ValueError,'exact inspected'):
            stage.validate_framebuffer_kernel(bytes(changed),inspection)

    def test_other_window_or_failed_fit_is_rejected(self):
        for key,value in [('window_start','0xc4000000'),('fits_early_test_window',False)]:
            changed=copy.deepcopy(inspection);changed[key]=value
            with self.assertRaises(ValueError):stage.validate_framebuffer_kernel(payload,changed)

    def test_userland_payload_is_not_a_display_checkpoint(self):
        with self.assertRaises(ValueError):
            stage.validate_framebuffer_kernel((root/'build-env/ace6-hello-timer-v1.xnup').read_bytes(),inspection)

    def test_explicit_flag_is_required_before_any_staging(self):
        result=subprocess.run([sys.executable,str(HERE/'stage-uefi.py'),'--mu','unused',
            '--layout','unused','--fdt','unused','--checkpoint','75'],capture_output=True,text=True)
        self.assertNotEqual(result.returncode,0)
        self.assertIn('requires explicit --framebuffer-probe',result.stderr)

    def test_actual_draw_region_is_inside_measured_framebuffer_reservation(self):
        text=(HERE/'Ace6FramebufferProbe.inc').read_text()
        match=re.search(r'x0 = (\d+), y0 = (\d+), columns = (\d+), rows = (\d+)',text)
        x,y,width,height=map(int,match.groups())
        self.assertLessEqual(x+width,1272);self.assertLessEqual(y+height,2800)
        self.assertLessEqual((y+height-1)*5088+(x+width)*4,5088*2800)
        nodes=soc.nodes_of((root/'device-info/memory-audit-v29/device-tree.dtb').read_bytes())
        regions=[r for p in nodes if p.startswith('/reserved-memory/') and p.endswith('/splash_region')
                 for r in preflight.tuples(nodes,p)]
        self.assertTrue(any(a<=0xfc800000 and 0xfc800000+5088*2800<=a+n for a,n in regions))
        self.assertEqual(width*height*4,1171456)

if __name__=='__main__':unittest.main(argv=[__file__]+remaining)
