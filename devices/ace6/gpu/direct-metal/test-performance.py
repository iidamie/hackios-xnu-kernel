"""Host-only synthetic samples for the K90 USB timeline adapter."""
import json
from pathlib import Path
import runpy
import tempfile
import unittest

P = runpy.run_path(str(Path(__file__).with_name('performance.py')))


class PerformanceTests(unittest.TestCase):
    def test_pipeline_replay_summary_deduplicates_usb_snapshots(self):
        line = ('say 29 backboardd: ace6-prewarm: backboardd replayed=7 reused=1 pending=2 '
                'refused=0 corrupt=0 total=10 ms=51\n')
        report = P['shader_cache_report'](line * 2 + line.replace('say 29', 'say 38'))
        self.assertEqual(report['pipeline_replay'], [
            dict(pid=pid, process='backboardd', replayed=7, reused=1, pending=2,
                 refused=0, corrupt=0, total=10, ms=51)
            for pid in (29, 38)
        ])

    def test_joint_window_uses_one_clock_and_deduplicates_ufs_samples(self):
        a = 'ace6-ufs: perf at 1000000 rd=2 rb=4096 wr=3 wb=4096 sync=1 cmd_us=90 waits=1 wait_us=10\n'
        b = 'ace6-ufs: perf at 2000000 rd=9 rb=1052672 wr=7 wb=8192 sync=4 cmd_us=3000 waits=11 wait_us=10010\n'
        cpu = ('direct: cpu 0 at 1800000 busy 400 request 2035200 read 1996800 limit 3100000 '
               'ceiling 3100000 temp 460 boosts 0 battery 370 refused 0\n')
        frames = [dict(latch_interval_us=8000, latch_observed_us=1001000),
                  dict(latch_interval_us=12000, latch_observed_us=1500000)]
        gpu = [dict(time_us=1500000, gpu_mhz=738)]
        windows = P['joint_windows'](a + b + cpu + b, frames, [dict(time_us=2000000)], gpu)
        self.assertEqual(len(windows), 1)
        w = windows[0]
        self.assertEqual(w['ufs_read_mib_s'], 1.0)
        self.assertEqual(w['ufs_wait_us'], 10000)
        self.assertEqual(w['ufs_command_us'], 2910)
        self.assertEqual(w['ufs_waits'], 10)
        self.assertEqual(w['cpu0_read_khz'], 1996800)
        self.assertIsNone(w['cpu1_busy_permille'])
        self.assertEqual(w['gpu_mhz'], 738)
        self.assertEqual(w['gpu_observed_submissions'], 1)
        self.assertEqual(w['latch_intervals'], 1)
        self.assertEqual(w['latch_p95_ms'], 12.0)
        self.assertEqual(P['joint_windows'](b + a.replace('1000000', '3000000'), [], [], []), [])

    def test_writeback_overlap_and_vnode_reuse(self):
        line = 'ace6-ufs: file sample=1 ino=11 vid=3 logical=5 submitted=8192 opener=worker\n'
        result = P['writeback_samples'](line * 2 + line.replace('sample=1', 'sample=3').replace('vid=3', 'vid=4'))
        self.assertEqual(result['samples'], 2)
        self.assertEqual(result['highest_sequence'], 3)
        self.assertEqual(len(result['top']), 2)

    def test_data_mount_and_write_counters(self):
        log = 'ace6-ufs: Data uuid_crc=ABCDEF12 xid=77\n'
        self.assertIsNone(P['ufs_report'](log)['data']['reused'])
        log += ('ace6-ufs: Data writes=1 bytes=4096 flushes=1 errors=0\n'
                'ace6-ufs: Data mounted reused=1 marker=1\n'
                'ace6-ufs: Data writes=4 bytes=16384 flushes=2 errors=0\n')
        data = P['ufs_report'](log)['data']
        self.assertTrue(data['mounted'] and data['reused'])
        self.assertEqual(data['initial_xid'], 77)
        self.assertEqual(data['last_io']['flushes'], 2)
        self.assertIsNone(data['exit_sync'])
        sync = P['ufs_report'](log + 'ace6-ufs: Data sync us=500 push=5 commit=0')['data']
        self.assertEqual(sync['exit_sync']['push'], 5)
        self.assertIsNotNone(sync['failure'])
        self.assertIsNotNone(P['ufs_report'](log + 'ace6-ufs: Data failed op=35')['data']['failure'])

    def test_data_exit_and_controller_handback(self):
        line = 'ace6-ufs: Data exit flush=0 xid=121 restored=1\n'
        report = P['ufs_report'](line)
        self.assertTrue(report['restored'])
        self.assertEqual(report['data']['exit_io'], {'flush': 0, 'xid': 121, 'restored': True})
        self.assertIsNone(report['data']['exit_sync'])
        for broken in ('flush=5 xid=121 restored=1', 'flush=0 xid=0 restored=1', 'flush=0 xid=121 restored=0'):
            self.assertIsNotNone(P['ufs_report']('ace6-ufs: Data exit ' + broken)['data']['failure'])

    def test_ufs_scan_distinguishes_stock_from_rejected_table(self):
        self.assertIsNone(P['ufs_report'](''))
        cap = 'ace6-ufs: capacity blocks=124135424 block_size=4096\n'
        gpt = 'ace6-ufs: GPT verified blocks=124135424 entries=32 used=15 darwin=0+0\n'
        done = 'ace6-ufs: RAM root, controller restored=1 status=000000\n'
        scan = P['ufs_report'](cap + gpt + gpt + done)
        self.assertEqual(len(scan['lines']), 3)
        self.assertTrue(scan['gpt_verified'] and scan['restored'])
        self.assertEqual(scan['darwin_bytes'], 0)
        self.assertFalse(scan['node_registered'])
        bad = P['ufs_report'](cap + 'ace6-ufs: GPT rejected\n' + done)
        self.assertFalse(bad['gpt_verified'])
        self.assertIsNone(bad['darwin_bytes'])
        self.assertIsNone(P['ufs_report'](cap)['restored'])

    def test_ufs_root_switch_and_io_require_independent_evidence(self):
        text = ('ace6-ufs: System header crc=ABCDEF12\n'
                'ace6-ufs: /dev/ufs_darwin read-only APFS blocks=2079234\n')
        report = P['ufs_report'](text)
        self.assertTrue(report['node_registered'])
        self.assertEqual(report['header_crc32'], 'abcdef12')
        self.assertEqual(report['system_bytes'], 8516542464)
        self.assertIsNone(report['root_switch_errno'])
        self.assertIsNone(report['root_switched'])
        native_log = (text + '[ ok ] the system image is the root, the RAM part of the boot on /private/ramboot\n'
                      '[ ok ] read the native arm64e dyld cache after switching root\n')
        native = P['ufs_report'](native_log)
        self.assertTrue(native['root_switched'] and native['dyld_cache_read'])
        self.assertIsNone(native['root_switch_errno'])
        self.assertIsNone(report['last_io'])
        switch = 'hakios: /flash is the root now, the one before it on /private/preboot: '
        self.assertEqual(P['ufs_report'](text + switch + '5\n')['root_switch_errno'], 5)
        self.assertFalse(P['ufs_report'](native_log + switch + '5\n')['root_switched'])
        text += ('ace6-ufs: requests=1 blocks=1 bytes=4096 errors=0\n'
                 '  its image id: Ace6 23G90\n' + switch + '0\n'
                 'ace6-ufs: requests=3 blocks=4 bytes=16384 errors=1\n')
        report = P['ufs_report'](text)
        self.assertEqual(report['image_id'], 'Ace6 23G90')
        self.assertEqual(report['root_switch_errno'], 0)
        native = P['ufs_report'](text.replace('/private/preboot', '/private/ramboot'))
        self.assertEqual(native['boot_mount'], '/private/ramboot')
        self.assertEqual(native['root_switch_errno'], 0)
        self.assertEqual(report['last_io'], dict(requests=3, blocks=4, bytes=16384, errors=1))

    def test_ufs_partition_samples_require_all_ranges_and_completion(self):
        text = ('ace6-ufs: capacity blocks=1024 block_size=4096\n'
                'ace6-ufs: GPT verified blocks=1024 entries=32 used=18 darwin=32+128\n')
        for i, name in enumerate(('darwin', 'darwin_var', 'darwin_nvram')):
            text += f'ace6-ufs: partition {name} start={32+128*i} blocks=128 type_ok=1\n'
            text += f'ace6-ufs: sample {name} blocks=32 first=11111111 last=22ABCDEF\n'
        self.assertIsNone(P['ufs_report'](text)['read_test_complete'])
        text += 'ace6-ufs: partition read test completed=1\n'
        report = P['ufs_report'](text)
        self.assertTrue(report['read_test_complete'])
        self.assertEqual(report['partitions']['darwin_nvram']['last'], '22abcdef')
        for field in ('sample darwin_var', 'type_ok=1', 'completed=1', 'GPT verified'):
            self.assertFalse(P['ufs_report'](text.replace(field, 'missing'))['read_test_complete'])

    def test_exit_tail_matches_boot_and_preserves_gap(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'host.txt').write_text('')
            (folder/'runtime-log-004.txt').write_text(
                'ACE6-RAMLOG 42\ntl: v 1 ready 100 shown 100 done 105\n')
            packet = ('ACE6-RAMLOG 42\nACE6-XNU-EXIT\n\n--- live tail ---\n'
                      'tl: v 3 ready 300 shown 300 done 310\n'
                      'adreno8: 23: gpu SMMU fault 0x8 at 0x1:0xc196020\n== PANIC: test\n')
            (folder/'usb-exit.txt').write_text(packet.replace('42', '43'))
            self.assertIsNone(P['analyze'](folder)['kernel_panic'])
            for name in ('usb-exit.txt', 'ramoops-exit.txt'):
                (folder/name).write_text(packet)
            report = P['analyze'](folder)
            self.assertEqual(report['kernel_panic'], '== PANIC: test')
            self.assertEqual(report['gpu_faults'], ['adreno8: 23: gpu SMMU fault 0x8 at 0x1:0xc196020'])
            self.assertEqual(report['last_swap'], 3)
            self.assertEqual(report['missing_overlap_before'], ['usb-exit.txt'])
            self.assertIsNone(report['software_copy']['active_fps'])

    def test_usb_panic_before_first_tag(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'host.txt').write_text('USB exit log received at 4.125s\n')
            packet = 'ACE6-RAMLOG 42\nACE6-XNU-EXIT\n== PANIC: PID 1\n'
            (folder/'ramoops-exit.txt').write_text(packet)
            self.assertIsNone(P['analyze'](folder)['kernel_panic'])
            (folder/'usb-exit.txt').write_text(packet)
            self.assertEqual(P['analyze'](folder)['kernel_panic'], '== PANIC: PID 1')

    def test_pause_and_percentiles(self):
        timing = P['rates']([10000, 10000, 90000, 90000])
        self.assertEqual(timing['active_fps'], 100)
        self.assertEqual(timing['fps_including_pauses'], 20)
        self.assertEqual(timing['pauses'], 2)
        self.assertEqual(timing['intervals']['p95_ms'], 90)

    def test_latch_pacing_checks_panel_delta(self):
        samples = [dict(latch_interval_us=elapsed, latch_panel_ticks=ticks)
                   for elapsed, ticks in ((8000, 1), (16000, 2), (50000, 6), (25000, None), (50000, 1))]
        result = P['latch_pacing'](samples)
        self.assertEqual(result, dict(panel_hz=120, observed_intervals=5, valid_panel_intervals=3,
                                     one_beat=1, two_beats=1, three_or_more_beats=1, longest_beats=6,
                                     at_least_25ms=3, at_least_50ms=2))

    def test_no_samples(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'host.txt').write_text('')
            report = P['analyze'](folder)
            self.assertIsNone(report['software_copy']['active_fps'])
            self.assertIsNone(report['latch_observation']['active_fps'])
            self.assertFalse(report['timeline_available'])
            self.assertIsNone(report['cpu'])

    def test_cpu_readback_and_per_core_gaps(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'host.txt').write_text('')
            sample = ('direct: cpu 1 at 100 busy 930 request 3072000 read 2841600 limit 3072000 '
                      'ceiling 3072000 temp 544 boosts 3 battery -273 refused 0\n'
                      'direct: cores at 100 permille 120 -1 0 0 10 90 900 880 preferred 192\n'
                      'tl: cf 1 9 3072 at 99 t1 w1 o0\n')
            (folder/'runtime-log-001.txt').write_text(sample * 2 +
                'direct: cpu 1 at 200 busy 300 request 1017600 read 0 limit 1017600 '
                'ceiling 3072000 temp -10000 boosts 0 battery 45 refused 1\n'
                'direct: cores at 200 permille 0 -1 0 0 10 90 100 0 preferred 0\n')
            cpu = P['analyze'](folder)['cpu']
            self.assertIsNone(cpu['restore_verified'])
            cluster = cpu['clusters'][1]
            self.assertEqual(cluster['samples'], 2)
            self.assertEqual(cluster['valid_reads'], 1)
            self.assertEqual(cluster['max_read_khz'], 2841600)
            self.assertEqual(cluster['accepted_changes'], 1)
            self.assertEqual(cluster['limited_samples'], 1)
            self.assertEqual(cluster['refused_samples'], 1)
            self.assertEqual(cpu['placement_windows'], 1)
            self.assertIsNone(cpu['cores'][1]['mean_pct'])
            self.assertEqual(cpu['cores'][6]['mean_pct'], 50)
            for name in ('samples', 'changes', 'cores'):
                self.assertTrue((folder/f'cpu-{name}.csv').is_file())

    def test_cpu_shutdown_only(self):
        detail = 'cpufreq: restore domain 1 deferred boot=3072000 before=1017600'
        with tempfile.TemporaryDirectory() as tmp:
            report = P['cpu_report'](Path(tmp), (detail + '\n') * 2 + 'cpufreq: stopped, restore verified=0\n')
            self.assertIs(report['restore_verified'], False)
            self.assertEqual(report['restore_lines'], [detail])
            report = P['cpu_report'](Path(tmp), 'cpufreq: stopped, restore verified=1\n')
            self.assertIs(report['restore_verified'], True)

    def test_overlap_and_gap(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'host.txt').write_text('')
            lines = []
            for i in (1, 2, 4):
                t = 20000 * i
                lines.append(f'tl: v {i} ready {t} shown {t+5} done {t+50}\n'
                             f'tl: l {i} at {t+100} frame {2*i} source ctl_flush\n')
            (folder / 'runtime-log-002.txt').write_text(''.join(lines[:2]))
            (folder / 'runtime-log-004.txt').write_text(''.join(lines[1:]))
            report = P['analyze'](folder)
            self.assertEqual(report['swap_events'], 3)
            self.assertEqual(report['missing_predecessors'], 1)
            self.assertEqual(report['latch_observation']['intervals']['n'], 1)
            self.assertEqual(report['latch_observation']['active_fps'], 50)
            self.assertEqual(report['copy_cost']['mean_ms'], 0.045)
            self.assertTrue((folder/'frame-timing.csv').exists())

    def test_gesture_excludes_idle_and_missing_latch(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'host.txt').write_text('')
            (folder / 'runtime-log-001.txt').write_text(
                'direct: ZAP PAS memory setup complete\n'
                'tl: Q 9 backboardd at 990001: 4 buffers, 2 big, 2048 words\n'
                'tl: Q 9 backboardd at 990001: 4 buffers, 2 big, 2048 words\n'
                'tl: Q 10 SpringBoard at 995001: 2 buffers, 1 big, 64 words\n'
                'milestone: first_frame at 1.000 s (swap 1)\n'
                'tl: v 1 ready 999800 shown 1000000 done 1000100\n'
                'tl: p 1 0 30000 60000 at 1400000\n'
                'tl: v 2 ready 1409900 shown 1410000 done 1410100\n'
                'tl: v 3 ready 1429900 shown 1430000 done 1430100\n')
            report = P['analyze'](folder)
            self.assertEqual(report['first_frame'], dict(kernel_s=1.0, swap=1))
            self.assertFalse(report['zap_auth_confirmed'])
            self.assertEqual(report['observed_submissions_by_process'], {'backboardd': 1, 'SpringBoard': 1})
            self.assertEqual(report['backboardd_tl_q_events'], 1)
            self.assertTrue((folder/'gpu-submissions.csv').exists())
            gesture, = report['gestures']
            self.assertEqual(gesture['software_copy']['fps_including_pauses'], 50)
            self.assertIsNone(gesture['latch_observation']['active_fps'])

    def test_hardware_and_metal_windows(self):
        memory, = P['memory_samples'](
            'memory: free 25, files 2535, programs 964, wired 5412 (4 surfaces 24, ramfs 333), '
            'compressor 0 (holding 0) MB; available 2561, kills below 351 (the idle) and 175 (anybody)\n')
        self.assertEqual(memory['available_mib'], 2561)
        self.assertEqual(memory['free_mib'], 25)
        self.assertEqual(memory['surfaces'], 4)
        rows = P['hardware_samples'](
            'direct: sample at 1000000 MHz 160 changes 0 temp_valid 0 tenths 0 swaps 2\n'
            'direct: sample at 2000000 MHz 342 changes 1 temp_valid 1 tenths 387 swaps 8\n')
        self.assertIsNone(rows[0]['gpu_c'])
        self.assertEqual(rows[1]['gpu_c'], 38.7)
        line = ('annibalemetal[SpringBoard 30]: tl: mt at 199724887 commits 1 encode 1107/1107 '
                'refresh 1/1 flush 354/354 completions 1 completed 1 errors 0 queue 17/17 '
                'fence 1752/1752 writeback 0/0 total 1769/1769 slow_lines 0\n')
        row, = P['metal_windows'](line + line)
        self.assertEqual(row['total_sum_us'], 1769)
        self.assertEqual(row['completed'], 1)
        self.assertEqual(row['errors'], 0)

    def test_sparse_samples(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'host.txt').write_text('')
            (folder / 'xnu-frames.json').write_text(json.dumps([
                dict(sequence=i, kernel_nanoseconds=ns, rgb565_sha256='abc')
                for i, ns in [(10, 1000000000), (130, 3000000000)]]))
            report = P['analyze'](folder)
            self.assertEqual(report['sample_distinct_pixels'], 1)
            self.assertIn('120,60.0', (folder / 'draw-samples.csv').read_text())
            self.assertIsNone(report['latch_observation']['active_fps'])

    def test_named_scenes_keep_joint_metrics_separate(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'scenario-plan.json').write_text(json.dumps({
                'schema_version': 1,
                'scenes': [
                    {'name': 'desktop', 'labels': ['left', 'right']},
                    {'name': 'app-library', 'labels': ['up'], 'setup_gestures': 0},
                ],
            }))
            gestures = [(1_000_000, 1_600_000), (1_700_000, 2_300_000), (4_000_000, 4_600_000)]
            _, scenes = P['scenario_windows'](folder, gestures)
            frames = [
                dict(swap=1, latch_interval_us=8000, latch_observed_us=1_500_000,
                     copy_interval_us=8000, copy_begin_us=1_500_000, copy_end_us=1_502_000,
                     copy_cost_us=2000, before_source_us=200, source_us=1500, after_source_us=300),
                dict(swap=2, latch_interval_us=12000, latch_observed_us=2_000_000,
                     copy_interval_us=12000, copy_begin_us=2_000_000, copy_end_us=2_004_000, copy_cost_us=4000),
                dict(swap=3, latch_interval_us=9000, latch_observed_us=4_500_000,
                     copy_interval_us=9000, copy_begin_us=4_500_000, copy_end_us=4_505_000, copy_cost_us=5000),
            ]
            joint = [
                dict(begin_us=1_000_000, end_us=1_700_000, ufs_read_bytes=4096,
                     ufs_write_bytes=2048, ufs_reads=2, ufs_writes=1, ufs_flushes=0,
                     ufs_waits=3, ufs_wait_us=1500),
                dict(begin_us=1_700_000, end_us=2_300_000, ufs_read_bytes=0,
                     ufs_write_bytes=4096, ufs_reads=0, ufs_writes=2, ufs_flushes=1,
                     ufs_waits=4, ufs_wait_us=2500),
                dict(begin_us=4_000_000, end_us=4_600_000, ufs_read_bytes=8192,
                     ufs_write_bytes=0, ufs_reads=4, ufs_writes=0, ufs_flushes=0,
                     ufs_waits=1, ufs_wait_us=500),
            ]
            cpu = {
                (1_200_000, 0): dict(time_us=1_200_000, domain=0, read_khz=1200000,
                                    cluster_c=50, limit_khz=1800000, ceiling_khz=2400000, refused=0),
                (4_200_000, 0): dict(time_us=4_200_000, domain=0, read_khz=2400000,
                                    cluster_c=60, limit_khz=2400000, ceiling_khz=2400000, refused=0),
            }
            sensors = [dict(time_us=1_500_000, gpu_mhz=734), dict(time_us=4_400_000, gpu_mhz=1100)]
            submissions = [dict(time_us=1_600_000, process='MercuryPosterExtension'),
                           dict(time_us=4_500_000, process='backboardd')]
            changes = [dict(time_us=1_200_000, touch=1), dict(time_us=2_000_000, touch=0)]
            reports = [P['summarize_scenario'](scene, frames, joint, submissions, sensors, cpu, [], changes)
                       for scene in scenes]

            self.assertEqual([row['name'] for row in reports], ['desktop', 'app-library'])
            self.assertEqual(reports[0]['display']['latch_observation']['intervals']['n'], 2)
            self.assertEqual(reports[0]['display']['copy_cost']['mean_ms'], 3)
            self.assertEqual(reports[0]['display']['source_timing']['source_us']['p50_ms'], 1.5)
            self.assertIsNone(reports[1]['display']['source_timing']['source_us'])
            self.assertEqual(reports[0]['ufs']['writes'], 3)
            self.assertEqual(reports[0]['gpu']['observed_submissions'], 1)
            self.assertEqual(reports[0]['gpu']['observed_submissions_by_process'], {'MercuryPosterExtension': 1})
            left, right = reports[0]['actions']
            self.assertEqual(left['first_observed_latch_ms'], 500)
            self.assertEqual(left['observed_cpu_touch_boost_changes'], 1)
            self.assertIsNone(left['ufs'])
            self.assertEqual(right['first_observed_latch_ms'], 300)
            self.assertEqual(right['ufs']['writes'], 2)
            groups = reports[0]['action_groups']
            self.assertEqual([group['label'] for group in groups], ['left', 'right'])
            self.assertEqual([group['first_observed_latch']['p50_ms'] for group in groups], [500, 300])
            self.assertEqual(reports[1]['display']['latch_observation']['intervals']['n'], 1)
            self.assertEqual(reports[1]['ufs']['reads'], 4)
            self.assertEqual(reports[1]['cpu'][0]['peak_read_khz'], 2400000)

    def test_long_latch_stages_require_a_matching_predecessor(self):
        before = dict(swap=7, latch_observed_us=10_000)
        after = dict(swap=8, latch_interval_us=28_000, latch_observed_us=38_000, submit_us=25_000,
                     ready_us=30_000, copy_begin_us=31_000, copy_end_us=34_000)
        stages = P['long_latch_stages']([after], [before, after])
        self.assertEqual(stages['paired'], 1)
        self.assertEqual(stages['stage_ms']['before_submit']['p50_ms'], 15)
        self.assertEqual(stages['stage_ms']['submit_to_ready']['p50_ms'], 5)
        self.assertEqual(stages['stage_ms']['copy']['p50_ms'], 3)
        self.assertEqual(P['long_latch_stages']([after], [after])['paired'], 0)

    def test_scene_alignment_stops_after_a_missing_or_shifted_touch(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'scenario-plan.json').write_text(json.dumps({
                'schema_version': 1,
                'initial_setup_gestures': 0,
                'initial_setup_starts': [],
                'scenes': [
                    {'name': 'desktop', 'labels': ['left', 'right'], 'setup_gestures': 0,
                     'setup_starts': [], 'starts': [[0.85, 0.55], [0.15, 0.55]]},
                    {'name': 'app-library', 'labels': ['up'], 'setup_gestures': 0,
                     'setup_starts': [], 'starts': [[0.5, 0.78]]},
                ],
            }))
            windows = [(100, 700), (800, 1400), (1500, 2100)]
            points = [
                {'time_us': 100, 'x': round(0.85 * 65535), 'y': round(0.55 * 65535)},
                {'time_us': 800, 'x': round(0.85 * 65535), 'y': round(0.55 * 65535)},
                {'time_us': 1500, 'x': round(0.5 * 65535), 'y': round(0.78 * 65535)},
            ]

            plan, scenes = P['scenario_windows'](folder, windows, points)
            reports = [P['summarize_scenario'](scene, [], [], [], [], {}, [])
                       for scene in scenes]

            self.assertEqual(plan['alignment_status'], 'failed')
            self.assertEqual(plan['alignment_error'], 'touch-start-mismatch')
            self.assertEqual(reports[0]['observed_gestures'], 1)
            self.assertEqual(reports[0]['status'], 'misaligned-input')
            self.assertEqual(reports[1]['observed_gestures'], 0)
            self.assertEqual(reports[1]['alignment_error'], 'not-attributed-after-sequence-error')

    def test_touch_start_points_deduplicate_usb_overlap_and_flag_ambiguity(self):
        text = ('tl: p 1 0 55705 36044 at 100\n'
                'tl: p 1 0 55705 36044 at 100\n'
                'tl: p 1 0 10000 36044 at 200\n'
                'tl: p 1 0 12000 36044 at 200\n')
        points = P['touch_start_points'](text)

        self.assertEqual(len(points), 2)
        self.assertEqual(points[0], {'time_us': 100, 'x': 55705, 'y': 36044})
        self.assertIsNone(points[1]['x'])

    def test_kernel_touch_phases_require_a_complete_matching_contact(self):
        scene = dict(actions=[dict(begin_us=1_000_000, end_us=1_130_000),
                              dict(begin_us=1_200_000, end_us=1_400_000)])
        touch = ('tl: p 1 9 100 200 at 1000020\n'
                 'tl: p 2 9 150 200 at 1015000\n'
                 'tl: p 3 9 150 200 at 1030000\n'
                 'tl: p 1 9 100 200 at 1200020\n'
                 'tl: p 2 9 150 200 at 1215000\n')
        latch = {n: (1_010_000 + (n-1)*8333, 100+n) for n in range(1, 7)}
        P['kernel_touch_phases'](touch, [scene], latch)
        self.assertEqual(scene['kernel_touch_phases']['matched_contacts'], 1)
        measured, incomplete = scene['actions']
        self.assertEqual(measured['touch_phases']['moving']['intervals'], 1)
        self.assertEqual(measured['touch_phases']['post_release']['intervals'], 2)
        self.assertNotIn('touch_phases', incomplete)

    def test_live_scenario_plan_matches_tap_script_order(self):
        directory = Path(__file__).parent
        plan = json.loads((directory / 'performance-scenarios.json').read_text())
        script = (directory / 'performance-scenarios.taps.txt').read_text()
        lines = P['scenario_script_lines'](script, plan)
        expected = list(plan['initial_setup_starts'])
        for scene in plan['scenes']:
            expected.extend(scene['setup_starts'])
            expected.extend(scene['starts'])
        self.assertEqual(len(lines), 32)
        marker_lines = [f'tl: scripted touch {line} {int(x * 65535)} {int(y * 65535)} at {n * 2_500_000}\n'
                        for n, (line, (x, y)) in enumerate(zip(lines, expected), 1)]
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'scenario-plan.json').write_text(json.dumps(plan))
            (folder / 'scenario-taps.txt').write_text(script)
            (folder / 'scenario-input.txt').write_text('kernel-touch\n')
            (folder / 'host.txt').write_text('')
            runtime_log = folder / 'runtime-log-001.txt'
            runtime_log.write_text('tl: p 1 0 2000 2000 at 1000\n' + ''.join(marker_lines))
            report = P['analyze'](folder)
            scenes = report['scenario_metrics']
            self.assertEqual(report['scenario_plan']['alignment'], 'verified')
            self.assertEqual(report['scenario_plan']['input_path'], 'kernel-touch')
            self.assertEqual([scene['name'] for scene in scenes],
                             ['desktop', 'app-library', 'notification-center', 'control-center'])
            self.assertEqual([scene['observed_gestures'] for scene in scenes], [6, 6, 8, 8])
            self.assertTrue(all(scene['status'] == 'complete' for scene in scenes))

            # The two setup swipes have identical coordinates. A line ID detects a lost one.
            runtime_log.write_text(''.join(marker_lines[:7] + marker_lines[8:]))
            report = P['analyze'](folder)
            scenes = report['scenario_metrics']
            self.assertEqual(report['scenario_plan']['alignment_error'], 'setup-input-unverified')
            self.assertEqual([scene['status'] for scene in scenes],
                             ['complete', 'misaligned-input', 'complete', 'complete'])
            self.assertEqual([scene['observed_gestures'] for scene in scenes], [6, 6, 8, 8])

            runtime_log.write_text(''.join(marker_lines[:2] + marker_lines[3:]))
            report = P['analyze'](folder)
            first = report['scenario_metrics'][0]
            self.assertEqual(first['alignment_error'], 'measurement-input-unverified')
            self.assertEqual([action['label'] for action in first['actions']], ['left', 'left', 'right', 'left', 'right'])


if __name__ == '__main__':
    unittest.main()
