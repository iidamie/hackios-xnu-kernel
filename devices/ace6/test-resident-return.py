"""Host regression for active RAM return. All USB endpoints are simulated."""

import contextlib
import hashlib
import json
import io
from pathlib import Path
import plistlib
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib


MODULE = runpy.run_path(str(Path(__file__).with_name('test-resident-ramboot.py')))
SUMMARY = runpy.run_path(str(Path(__file__).with_name('summarize-desktop-run.py')))
KEYBOARD = runpy.run_path(str(Path(__file__).with_name('seed-keyboard-ios26.py')))


class ReturnTests(unittest.TestCase):
    def test_manual_return_is_recognized(self):
        method = MODULE['runtime_return_method']
        self.assertEqual(method('--- 5 fingers held on the screen for 1500 ms: back to the loader ---\n'),
                         'five-finger hold')
        self.assertEqual(method(MODULE['HOST_RETURN_BANNER']), 'host request')
        self.assertEqual(method(MODULE['TIMED_RETURN_BANNER']), 'timer fallback')
        self.assertIsNone(method('ace6-usb: quiesced started=1 quiet=1 pages=0 errors=0'))

    def test_direct_frames_require_the_current_capture_switch(self):
        validate = MODULE['validate_resident_arguments']
        manifest = {'graphics_backend': 'direct-metal'}
        validate(manifest)
        validate({}, True)
        for args in ('ace6_direct_capture=1', 'ace6_direct_capture=0x1', 'ace6_direct_capture=2'):
            validate(dict(manifest, boot_args=args), True)
        for args in ('', 'ace6_desktop_capture=1', 'ace6_direct_capture=0',
                     'ace6_direct_capture=invalid', 'ace6_direct_capture=1 ace6_direct_capture=0'):
            with self.subTest(boot_args=args), self.assertRaises(ValueError):
                validate(dict(manifest, boot_args=args), True)

    def test_resident_root_requires_explicit_common_ufs_disable(self):
        validate = MODULE['validate_resident_arguments']
        validate({'ufs_mode': 'root-ro', 'boot_args': 'ufs=0 root_apfs=ufs_darwin buttons'})
        validate({})
        for args in ('root_apfs=ufs_darwin', 'ufs=1 root_apfs=ufs_darwin',
                     'ufs=0 ufs=1 root_apfs=ufs_darwin', 'ufs=0',
                     'ufs=0 root_apfs=other', 'ufs=0 root_apfs=ufs_darwin root_apfs=other'):
            with self.assertRaises(ValueError):
                validate({'ufs_mode': 'root-ro', 'boot_args': args})

    def test_disabled_timer_uses_the_full_capture_deadline(self):
        plan = MODULE['runtime_capture_plan']
        self.assertEqual(plan('loader_return_after=0 touch_lat=1', 1800), (1800, 1800))
        self.assertEqual(plan('loader_return_after=0', None), (150, 150))
        self.assertEqual(plan('loader_return_after=180', None), (180, 210))
        self.assertEqual(plan('loader_return_after=180', 300), (180, 300))
        self.assertEqual(plan('loader_return_after=180', 90), (90, 90))
        self.assertEqual(plan('', None), (120, 150))

    def test_active_return_keeps_a_full_shutdown_window(self):
        plan = MODULE['runtime_capture_plan']
        self.assertEqual(plan('loader_return_after=0', None, 120), (210, 210))
        self.assertEqual(plan('loader_return_after=180', None, 90), (180, 210))
        self.assertEqual(plan('loader_return_after=0', 170, 120), (170, 170))
        self.assertEqual(plan('loader_return_after=0', None, None), (150, 150))

    def test_direct_fence_is_not_a_writer(self):
        import struct
        header = struct.pack('<4sIII', b'AC6F', 64, 140, 1)
        layer = MODULE['FRAME_LAYER'].pack(17, 33, 12, 90)
        with tempfile.TemporaryDirectory() as folder:
            for flags, source in ((6, 'unattributed'), (2, 'gpu-handoff')):
                saved = {}
                frame = MODULE['FRAME_HEADER'].pack(1, 500, 2, 1, 1, flags, 0, 7)
                data = header + frame + layer * 4 + bytes(64 * 140 * 2)
                MODULE['save_desktop_frames'](data, Path(folder), saved)
                self.assertEqual(saved[1]['source'], source)
                if flags & 4:
                    self.assertEqual(saved[1]['layers'][0]['direct_surface_fence'], 90)
                    self.assertIsNone(saved[1]['layers'][0]['metal_completion_token'])
                    self.assertEqual(saved[1]['late_flushes_total'], 7)

    def test_fence_progress_observations(self):
        def line(t, fence, observed, retired):
            return (f'ACE6 DESKTOP GPU PROGRESS elapsed-ms={t} submits={fence-7} retired={retired} '
                    f'submitted-fence={fence} memptr-fence={observed}\n')

        summarize = SUMMARY['pending_after_writeback']
        delayed = line(111029, 201, 201, 193) + line(116029, 201, 201, 193)
        self.assertEqual(summarize(delayed), dict(fence=201, span_ms=5000))
        done = line(121029, 201, 201, 194) + line(126029, 202, 202, 194)
        self.assertEqual(summarize(delayed + done), summarize(delayed))
        self.assertEqual(summarize(line(8000, 18, 17, 10) + line(13000, 18, 18, 10))['span_ms'], 0)
        self.assertIsNone(SUMMARY['progress_window'](delayed))
        self.assertEqual(SUMMARY['progress_window'](line(95000, 101, 101, 94) +
                                                   line(136000, 224, 224, 217))['retired_per_second'], 3)

    def test_keyboard_seed(self):
        seed = KEYBOARD['seed_keyboard']
        with tempfile.TemporaryDirectory() as tmp:
            aux = Path(tmp)
            prefs = aux / 'var/mobile/Library/Preferences/com.apple.keyboard.preferences.plist'
            prefs.parent.mkdir(parents=True)
            skel = aux / 'etc/var.skel'
            skel.parent.mkdir()
            skel.write_text('')
            with self.assertRaises(ValueError):
                seed(aux)
            skel.write_text('d\t755\t501\t501\t/private/var/mobile/Library/Preferences\n')
            self.assertEqual(seed(aux), prefs)
            key = 'DidShowContinuousPathIntroduction'
            self.assertEqual(plistlib.loads(prefs.read_bytes()), {key: True})
            entry = 'f\t600\t501\t501\t/private/{0}\t/{0}\n'.format(prefs.relative_to(aux).as_posix())
            self.assertTrue(skel.read_text().endswith(entry))
            prefs.write_bytes(plistlib.dumps({'other': 123, key: False}))
            seed(aux)
            self.assertEqual(plistlib.loads(prefs.read_bytes()), {'other': 123, key: True})
            self.assertEqual(skel.read_text().count(entry), 1)
            skel.write_text(skel.read_text() + entry)
            with self.assertRaises(ValueError):
                seed(aux)

    def test_pool_summary(self):
        pool = SUMMARY['pool_summary']
        setup = 'ACE6 DESKTOP POOL reserve-mib=512 target-mib=768 status=0 allocation=0 wc=1 wc-status=0\n'
        end = 'ACE6 DESKTOP POOL retire=0 bytes=536870912 peak=498221056 live=0 hits=1261 fallback=28 extents=1\n'
        errors = ''.join(f'ACE6 DESKTOP BO stage=backing failure={n} status=e00002bd\n' for n in (1, 2, 4))
        summary = pool(setup + errors + end)
        self.assertEqual(summary['reserved_mib'], 512)
        self.assertEqual(summary['target_mib'], 768)
        self.assertEqual(summary['fallback'], 28)
        self.assertEqual(summary['failure_lower_bounds'], {'backing': 4})
        self.assertIsNone(pool(''))
        self.assertEqual(pool(setup.replace('reserve-mib=512', 'reserve-mib=0'))['reserved_mib'], 0)
        for bad in ('', end.replace('536870912', '4096'), end.replace('498221056', '536870913')):
            with self.assertRaises(ValueError):
                pool(setup + bad)

    def test_submit_byte_formats(self):
        prefix = 'ACE6 DESKTOP SUBMIT US '
        fields = 'cleared=123 copied=456 vm-clean=2443444224'
        old = prefix + 'n=338 ' + fields + 'ACE6 DESKTOP GPU DRAIN n=0'
        sample = next(SUMMARY['records'](old, prefix))
        self.assertEqual(sample['n'], 338)
        read = SUMMARY['submission_bytes']
        self.assertEqual(read(old, sample)['vm-clean'], 2443444224)
        new = 'ACE6 DESKTOP SUBMIT BYTES n=338 ' + fields
        self.assertEqual(read(new, dict(n=338)), read(old, sample))
        with self.assertRaises(ValueError):
            read(new, dict(n=339))

    def test_desktop_mapping_counts(self):
        summarize = SUMMARY['mapping_summary']
        baseline = {'peak': 1024, 'capacity': 16384, 'mapped-bytes': 1234, 'window-end': 4096}
        self.assertFalse(summarize([baseline])['above_v123_limit'])
        self.assertTrue(summarize([dict(baseline, peak=1025), baseline])['above_v123_limit'])
        for change in (dict(peak=16385), dict(peak=-1), dict(capacity=2048)):
            with self.assertRaises(ValueError):
                summarize([baseline, dict(baseline, **change)])

    def test_desktop_retirement(self):
        verify = MODULE['verify_desktop_retirement']
        log = ('ACE6 DESKTOP GPU DRAIN reason=3 opens=2 closes=2 submits=176 completed=176 fence=183 wptr=7\n'
               'ACE6 DESKTOP GPU RETIRE safe=1 submits=176 completed=176 fence=183\n'
               'ACE6 DESKTOP POOL reserve-mib=512\n'
               'ACE6 DESKTOP POOL retire=0 bytes=536870912 live=0 extents=1\n'
               'ace6-client-worker: state=131 safe=1 finished=1\n')
        self.assertEqual(verify(log)['completed'], 176)
        for before, after in (('safe=1', 'safe=0'), ('completed=176', 'completed=175'),
                              ('closes=2', 'closes=1'), ('fence=183', 'fence=182'),
                              ('live=0', 'live=1'), ('finished=1', 'finished=0'),
                              ('POOL retire=0', 'POOL retire=e00002d5'), ('POOL retire=0', 'missing')):
            with self.subTest(field=before), self.assertRaises(ValueError):
                verify(log.replace(before, after, 1))

    def test_desktop_failure_detection(self):
        import re
        failure = re.compile(MODULE['DESKTOP_FAILURE'])
        self.assertRegex('hakios: crash SpringBoard[30] signal 10 pc 123', failure)
        self.assertRegex('hakios: crash backboardd[33] signal 11 pc 107cb88f0', failure)
        self.assertRegex('ACE6 DESKTOP BO stage=object-slots failure=1 status=e00002be', failure)
        self.assertRegex('ACE6 VULKAN MEMORY pid=33 BoAlloc VK_ERROR_OUT_OF_DEVICE_MEMORY', failure)
        self.assertRegex('native-metal: texture: OutOfMemory(Device)', failure)
        self.assertRegex('adreno8: 14: FAILED; the steps after it are not attempted', failure)
        self.assertRegex('sbmetal26: backboardd[33] registration device=0', failure)
        self.assertNotRegex('sbmetal26: backboardd[33] registration device=1', failure)
        self.assertNotRegex('hakios: crash nearbyd[123] signal 6', failure)
        self.assertNotRegex('heap texture: OutOfMemory(Heap)', failure)
        self.assertNotRegex('ACE6 DESKTOP FENCE TIMEOUT fence=518 budget_ns=0', failure)
        classify = MODULE['desktop_return_event']
        retired = 'ACE6 RUNTIME EXIT reason=2 elapsed-ms=165000\ngpu2-m2v: device lost: wait failed'
        self.assertIn('service ended', classify(retired, failure))
        self.assertIn('OutOfMemory(Device)', classify('OutOfMemory(Device)\n' + retired, failure))
        self.assertIsNone(classify('ACE6 DESKTOP FENCE TIMEOUT fence=518 budget_ns=0', failure))

    def test_idle_capture(self):
        idle = MODULE['no_new_handoff']
        layer = dict(pid=33, surface=2, generation=26, metal_completion_token=61)
        frame = dict(source='gpu-handoff', layers=[layer], rgb565_sha256='same')
        self.assertFalse(idle({26: frame}, 26, 14))
        self.assertTrue(idle({26: frame, 39: frame}, 26, 15))
        for changed in (dict(source='cpu-write-observed'), dict(rgb565_sha256='different'),
                        dict(layers=[dict(layer, metal_completion_token=62)])):
            self.assertFalse(idle({26: frame, 39: dict(frame, **changed)}, 26, 20))

    def test_slow_gpu_retirement(self):
        self.simulate_stop(False)

    def test_direct_reset_after_ack(self):
        self.simulate_stop(True)

    def simulate_stop(self, direct):
        now, stop_time, stops, snapshots = 0, None, 0, 0
        staged, looped, phase = b'', False, 'android'
        final = (MODULE['HOST_RETURN_BANNER'] + '\nace6-usb: quiesced started=1 quiet=1 pages=0 errors=0\n').encode()

        def sleep(seconds):
            nonlocal now
            now += seconds

        def run(argv, **kwargs):
            nonlocal staged, phase, looped, stop_time, stops, snapshots
            tool, _, serial, *cmd = argv
            text = ''
            if tool.endswith('adb.exe'):
                if cmd == ['reboot', 'bootloader']:
                    phase = 'stock'
                elif phase == 'android':
                    text = '_a' if cmd[-1] == 'ro.boot.slot_suffix' else '1'
            elif cmd[0] == 'boot':
                self.assertEqual(phase, 'stock')
                phase = 'loader'
            elif cmd == ['oem', 'run']:
                phase = 'xnu'
            elif cmd == ['oem', 'ramdisk']:
                self.assertTrue(direct)
            elif cmd == ['oem', 'stop']:
                self.assertEqual(phase, 'xnu')
                stop_time = now
                stops += 1
                if direct:
                    phase = 'android'
            elif cmd == ['oem', 'reboot']:
                self.assertEqual(phase, 'returned')
                phase = 'android'
            elif cmd == ['oem', 'log']:
                staged = final
            elif cmd[0] == 'stage':
                staged = Path(cmd[1]).read_bytes()
            elif cmd[0] == 'get_staged':
                Path(cmd[1]).write_bytes(staged)
                if phase == 'xnu':
                    looped = True
            elif cmd[0] == 'oem' and cmd[1] in ('log-head', 'log-tail'):
                self.assertEqual(phase, 'xnu')
                if stop_time is None:
                    staged = b'ready'
                else:
                    snapshots += 1
                    staged = f'GPU retirement {snapshots}'.encode()
            elif cmd[0] == 'getvar':
                name = cmd[1]
                if name == 'log-bytes':
                    if stop_time is None or now - stop_time < 15:
                        return subprocess.CompletedProcess(argv, 1, '', 'loader offline')
                    phase = 'returned'
                products = {'stock': 'sun', 'loader': MODULE['PRODUCT'], 'returned': MODULE['PRODUCT'],
                            'xnu': 'ace6-xnu-usb'}
                values = {
                    'product': products.get(phase), 'current-slot': 'a', 'unlocked': 'yes',
                    'root-limit': '4000', 'root-bytes': '4000',
                    'is-userspace': 'no', 'kernel-state': 'running', 'gpu-batch-stage': '101',
                    'max-download-size': '10000', 'ram-bytes': f'{len(staged):x}',
                    'ram-crc32': f'{zlib.crc32(staged):x}', 'log-bytes': f'{len(final):x}',
                    'xnu-rx-bytes': '10000' if looped else '0',
                    'xnu-tx-bytes': '10000' if looped else '0',
                }
                text = f'{name}: {values[name]}'
            else:
                self.fail(f'unexpected command {serial} {cmd}')
            return subprocess.CompletedProcess(argv, 0, text, '')

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / 'evidence'
            (root / 'stage1.img').write_bytes(b'stage1')
            (root / 'ram.xnup').write_bytes(b'test')
            args = ['test', '--tools', str(root), '--serial', 'test', '--stage1', str(root / 'stage1.img'),
                    '--payload', str(root / 'ram.xnup'), '--output', str(output), '--runtime-usb',
                    '--runtime-logs', '--active-return-after', '15']
            if direct:
                (root / 'system.apfs').write_bytes(bytes(16384))
                args.extend(['--root', str(root / 'system.apfs')])
                (root / 'ram.xnup.json').write_text(json.dumps({
                    'graphics_backend': 'direct-metal', 'resident_root_bytes': 16384,
                    'resident_root_sha256': hashlib.sha256(bytes(16384)).hexdigest(),
                    'payload_sha256': hashlib.sha256(b'test').hexdigest(),
                }))
            with patch.object(sys, 'argv', args), patch('subprocess.run', run), \
                    patch('time.monotonic', lambda: now), patch('time.sleep', sleep), \
                    contextlib.redirect_stdout(io.StringIO()):
                MODULE['main']()
            self.assertEqual(stops, 1)
            self.assertEqual(phase, 'android')
            if direct:
                self.assertFalse((output / 'returned-log.txt').exists())
                self.assertEqual((output / 'runtime-log-before-stop.txt').read_bytes(), b'ready')
                self.assertIn('teardown unverified', (output / 'host.txt').read_text())
                self.assertIn('Android boot completed on slot _a', (output / 'host.txt').read_text())
                return
            self.assertGreaterEqual(snapshots, 3)
            self.assertEqual(len(list(output.glob('runtime-log-after-stop-*.txt'))), 2)
            self.assertEqual((output / 'runtime-log-after-stop-first.txt').read_text(), 'GPU retirement 1')
            self.assertEqual((output / 'runtime-log-after-stop-latest.txt').read_text(), f'GPU retirement {snapshots}')
            self.assertEqual((output / 'returned-log.txt').read_bytes(), final)


if __name__ == '__main__':
    unittest.main()
