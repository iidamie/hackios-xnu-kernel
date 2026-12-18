import argparse
import importlib.util
from pathlib import Path
import unittest

HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('stage',HERE/'stage-uefi.py')
stage=importlib.util.module_from_spec(spec);spec.loader.exec_module(stage)
parser=argparse.ArgumentParser();parser.add_argument('--workspace',type=Path,required=True)
args,remaining=parser.parse_known_args()
payload=(args.workspace/'build-env/ace6-hello-timer-v1.xnup').read_bytes()

class TimerPayload(unittest.TestCase):
    def test_actual_known_pid1_is_accepted(self):
        self.assertEqual(stage.validate_timer_ramdisk(payload)['program_bytes'],16496)

    def test_changed_executable_is_rejected(self):
        at=8
        while payload[at:at+16].rstrip(b'\0')!=b'ramdisk':
            at+=24+((int.from_bytes(payload[at+16:at+20],'little')+15)&~15)
        changed=bytearray(payload);changed[at+24+128]^=1
        with self.assertRaisesRegex(ValueError,'exact previously tested'):
            stage.validate_timer_ramdisk(bytes(changed))

    def test_kernel_only_and_truncated_payload_are_rejected(self):
        with self.assertRaises(ValueError):
            stage.validate_timer_ramdisk((args.workspace/'build-env/ace6-startup-v2.xnup').read_bytes())
        with self.assertRaises(ValueError): stage.validate_timer_ramdisk(payload[:100])

if __name__=='__main__':unittest.main(argv=[__file__]+remaining)
