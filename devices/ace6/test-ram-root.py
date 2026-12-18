import argparse
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
HERE=Path(__file__).resolve().parent
p=argparse.ArgumentParser();p.add_argument('--workspace',type=Path,required=True);args,rest=p.parse_known_args()
root=args.workspace
spec=importlib.util.spec_from_file_location('verify',HERE/'verify-stage1-dispatch.py');verify=importlib.util.module_from_spec(spec);spec.loader.exec_module(verify)
payload=root/'build-env/ace6-ram-root-v1.xnup'
class Root(unittest.TestCase):
    def validate(self,path,profile):
        return subprocess.run([sys.executable,str(HERE/'validate-early-payload.py'),str(path),'--launch-checkpoint','0']+(['--ram-root'] if profile else []),capture_output=True)
    def test_root_requires_explicit_profile(self):
        self.assertEqual(self.validate(payload,True).returncode,0)
        self.assertNotEqual(self.validate(payload,False).returncode,0)
    def test_old_timer_is_not_a_root(self):
        self.assertNotEqual(self.validate(root/'build-env/ace6-framebuffer-timer-v1.xnup',True).returncode,0)
    def test_corrupt_root_is_rejected(self):
        data=bytearray(payload.read_bytes());at=8;found=False
        while data[at]:
            size=int.from_bytes(data[at+16:at+20],'little')
            if data[at:at+16].rstrip(bytes(1))==b'ramdisk':
                data[at+24+size-1]^=1;found=True;break
            at+=24+((size+15)&~15)
        self.assertTrue(found)
        with tempfile.TemporaryDirectory() as d:
            path=Path(d)/'bad.xnup';path.write_bytes(data)
            self.assertNotEqual(self.validate(path,True).returncode,0)
    def test_loader_abi_is_separate(self):
        data=(root/'build-env/artifacts/ace6-ram-root-loader-v1/ace6-early-loader.efi').read_bytes()
        self.assertEqual(verify.verify_window_stamp(data,True,True)['abi_version'],4)
        with self.assertRaises(ValueError):verify.verify_window_stamp(data,True)
    def test_known_abi3_stays_separate(self):
        data=(root/'build-env/artifacts/ace6-expanded-loader-v1/ace6-early-loader.efi').read_bytes()
        self.assertEqual(verify.verify_window_stamp(data,True)['abi_version'],3)
        with self.assertRaises(ValueError):verify.verify_window_stamp(data,True,True)
if __name__=='__main__':unittest.main(argv=[__file__]+rest)
