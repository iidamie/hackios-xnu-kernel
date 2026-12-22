"""Host-only synthetic samples for the K90 USB timeline adapter."""
import json
import csv
from pathlib import Path
import runpy
import tempfile
import unittest

P = runpy.run_path(str(Path(__file__).with_name('performance.py')))


class PerformanceTests(unittest.TestCase):
    def test_producer_wait_correlates_only_same_segment_deliveries(self):
        report = P['PLATFORM_REPORTS']['motion_scheduler_counters']
        def sample(swap, at, user, runnable):
            return (f'tl: sched {swap} tid 3 at {at} user {user} system 0 runnable {runnable} '
                    f'made {at-2} dispatch {at-1} cpu 6 pri 47 base 31\n')
        def delivery(posted, read, sent):
            return f'tl: i 2 posted {posted} read {read} sent {sent}\n'
        log = sample(1, 100, 10, 20) + sample(2, 1000, 20, 40)
        log += 'tl: v 1 ready 120 shown 130 done 200\ntl: l 1 at 300 frame 1 source ctl_flush\n'
        log += delivery(190, 200, 299) + delivery(290, 295, 300)
        log += delivery(700, 710, 720) * 2 + delivery(990, 995, 1001)
        log += delivery(800, 799, 801) + delivery(805, 810, 809)
        targets = [dict(swap=2, longest='before_begin', before_begin_us=700, start_us=200, end_us=1200)]
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = report(folder, log, targets, P['describe'], P['write_csv'])
            self.assertEqual(result['frames_with_observed_move_delivery_after_latch'], 1)
            self.assertEqual(result['after_first_observed_move_delivery']['max_ms'], .7)
            self.assertEqual(result['after_last_observed_move_delivery']['max_ms'], .28)
            rows = list(csv.DictReader((folder/'motion-scheduler.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['observed_moves_after_previous_latch'], '2')
            self.assertEqual(rows[0]['last_observed_move_sent_us'], '720')
            cutoff = log[:log.index('tl: i')] + '\n--- snapshot discontinuity ---\n' + log[log.index('tl: i'):]
            result = report(folder, cutoff, targets, P['describe'], P['write_csv'])
            self.assertEqual(result['frames_with_observed_move_delivery_after_latch'], 0)
            self.assertIsNone(result['after_last_observed_move_delivery'])
            absent = log.replace('tl: l 1 at 300 frame 1 source ctl_flush', 'unobserved latch')
            report(folder, absent, targets, P['describe'], P['write_csv'])
            rows = list(csv.DictReader((folder/'motion-scheduler.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['observed_moves_after_previous_latch'], '')
            self.assertEqual(rows[0]['first_observed_move_sent_us'], '')

    def test_inset_video(self):
        window = 'tl: stage at 21 mode blend_dpu frames 4 partial 0 matched 1 bytes 800 dpu 80 cpu 0 inset 2 end\n'
        with tempfile.TemporaryDirectory() as temp:
            log = window * 2 + window.replace('blend_dpu', 'rgb_dpu') + window.replace('21', '22').replace('inset 2', 'inset 5')
            report = P['profile_counters'](Path(temp), log)['display_staging']
            self.assertEqual(report['samples'], 1)
            self.assertEqual(report['by_mode']['blend_dpu']['inset_video_frames'], 2)

    def test_staging_windows_by_mode(self):
        native = 'tl: stage at 11 mode native frames 3 partial 0 matched 2 bytes 42739200 dpu 0 cpu 0 end\n'
        hybrid = 'tl: stage at 11 mode rgb_hybrid frames 1 partial 1 matched 0 bytes 15000000 dpu 7 cpu 9 end\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            log = (native + hybrid) * 2 + native.replace('at 11', 'at 12')
            report = P['profile_counters'](folder, log)['display_staging']
            self.assertEqual(report['samples'], 3)
            self.assertEqual(report['by_mode']['native']['matched_pitch_frames'], 4)
            self.assertEqual(report['by_mode']['native']['staged_bytes'], 85478400)
            self.assertEqual(report['by_mode']['rgb_hybrid']['cpu_layer_pixels'], 9)
            self.assertEqual(len((folder/'display-staging.csv').read_text().splitlines()), 4)
            bad = native + native.replace('matched 2', 'matched 1') + hybrid[:-5]
            bad += '\n' + hybrid.replace('partial 1', 'partial 2')
            self.assertIsNone(P['profile_counters'](folder, bad))

    def test_display_worker_times_and_piece_counts(self):
        report = P['PLATFORM_REPORTS']['display_worker_counters']
        old = ('tl: src 1 begin 10 end 1010 layers 1 dirty 0 draw 900 mode helper band 2800 '
               'surf 5 fmt 0x42475241 p 800@2 h 400@6 top 0/0 clk 0\n')
        new = old.replace('src 1', 'src 2').replace('begin 10', 'begin 2010').replace('end 1010', 'end 3010')
        new = new.replace('p 800@2 h 400@6', 'p 700@3 h 680@4').replace('clk 0', 'clk 0 pieces 15/29/44')
        multi = new.replace('src 2', 'src 3').replace('mode helper', 'mode blend_dpu')
        multi = multi.replace('pieces 15/29/44', 'pieces 5/9/44')
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = report(folder, (old + new + multi) * 2, P['describe'], P['write_csv'])
            self.assertEqual(result['samples'], 3)
            self.assertEqual(result['by_mode']['helper']['different']['imbalance_at_least_30_percent'], 1)
            self.assertEqual(result['by_mode']['helper']['same']['piece_samples'], 1)
            self.assertEqual(result['by_mode']['helper']['same']['first_two_piece_counts_differ'], 1)
            rows = list(csv.DictReader((folder/'display-workers.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['presenter_pieces'], '')
            self.assertEqual(rows[1]['helper_pieces'], '29')
            conflict = old.replace('p 800@2', 'p 700@2')
            self.assertIsNone(report(folder, old + conflict, P['describe'], P['write_csv']))
            for line in (new.replace('15/29/44', '15/30/44'), new.replace('15/29/44', '0/0/0'),
                         new.replace('@4', '@8'), new.replace('draw 900', 'draw 600')):
                self.assertIsNone(report(folder, line, P['describe'], P['write_csv']))
            self.assertIn('display_workers', P['profile_counters'](folder, new))

    def test_input_service_timeline_and_sparse_batches(self):
        log = ('tl: input phase thread-start at 100\n'
               'tl: input phase device-open at 200\n'
               'tl: input phase server-delay-end at 3000200\n'
               'tl: input batch at 3010000 read 3009000 count 64 skipped 60 batches 1 samples 64\n'
               'tl: input batch at 3020000 read 3019000 count 1 skipped 0 batches 128 samples 191\n')
        log += '\n--- snapshot discontinuity ---\ntl: input phase reader-ready at 4000000\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = P['profile_counters'](folder, log + '\n--- snapshot discontinuity ---\n' + log)['input_service']
            self.assertEqual(result['phase_markers'], 4)
            self.assertEqual(result['observed_phases'][2]['elapsed_us'], 3000000)
            self.assertIsNone(result['observed_phases'][3]['elapsed_us'])
            self.assertEqual(result['largest_observed_batch'], 64)
            self.assertEqual(result['observed_skipped_moves'], 60)
            self.assertEqual(result['batch_markers'], 2)
            self.assertEqual(result['batch_processing']['max_ms'], 1)
            self.assertTrue((folder/'input-service-phases.csv').is_file())
            self.assertTrue((folder/'input-batches.csv').is_file())
            invalid = ('tl: input batch at 100 read 200 count 1 skipped 0 batches 1 samples 1\n'
                       'tl: input batch at 300 read 200 count 65 skipped 0 batches 1 samples 65\n'
                       'tl: input batch at 300 read 200 count 1 skipped 2 batches 1 samples 1\n')
            self.assertIsNone(P['profile_counters'](folder, invalid))

    def test_motion_scheduler_predecessor_and_gaps(self):
        def sample(swap, at, user, system, runnable, tid=31):
            return (f'tl: sched {swap} tid {tid} at {at} user {user} system {system} runnable {runnable} '
                    f'made {at-40} dispatch {at-20} cpu 6 pri 47 base 31\n')

        log = sample(1, 100, 10, 10, 30) + sample(8, 800, 0, 0, 0, tid=99)
        log += sample(2, 1000, 110, 110, 330)
        log += 'tl: v 1 ready 120 shown 130 done 200\ntl: l 1 at 300 frame 1 source ctl_flush\n'
        log += '\n--- snapshot discontinuity ---\n' + sample(3, 3000, 200, 200, 600)
        log += sample(4, 4000, 220, 230, 700)
        targets = [dict(swap=n, longest='before_begin', before_begin_us=700, start_us=start, end_us=end)
                   for n, start, end in ((2, 200, 1200), (3, 2000, 3200), (4, 3200, 4200))]
        report = P['PLATFORM_REPORTS']['motion_scheduler_counters']
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = report(folder, log + '\n--- snapshot discontinuity ---\n' + log,
                            targets, P['describe'], P['write_csv'])
            self.assertEqual(result['matched_pre_begin_frames'], 2)
            self.assertEqual(result['runnable_wait']['max_ms'], .1)
            self.assertEqual(result['after_previous_copy_end']['n'], 1)
            self.assertEqual(result['after_previous_copy_end']['max_ms'], .8)
            self.assertEqual(result['after_previous_latch_observed']['max_ms'], .7)
            rows = list(csv.DictReader((folder/'motion-scheduler.csv').read_text(encoding='utf8').splitlines()))
            self.assertEqual([row['previous_swap'] for row in rows], ['1', '3'])
            self.assertEqual(rows[1]['after_previous_copy_end_us'], '')
            self.assertEqual(rows[0]['blocked_us'], '600')
            # Conflicting markers and observations outside the measured
            # interval cannot establish a preceding completion time.
            conflicting = 'tl: v 1 ready 120 shown 130 done 220\n' + log
            report(folder, conflicting, targets, P['describe'], P['write_csv'])
            rows = list(csv.DictReader((folder/'motion-scheduler.csv').read_text(encoding='utf8').splitlines()))
            self.assertEqual(rows[0]['previous_copy_end_us'], '')
            future = log.replace('done 200', 'done 1300').replace('at 300 frame', 'at 1300 frame')
            result = report(folder, future, targets, P['describe'], P['write_csv'])
            self.assertIsNone(result['after_previous_copy_end'])
            self.assertIsNone(result['after_previous_latch_observed'])

    def test_repeated_scheduler_sample_preserves_observed_interval(self):
        first = 'tl: sched 1 tid 3 at 100 user 10 system 10 runnable 30 made 60 dispatch 80 cpu 6 pri 47 base 31\n'
        second = 'tl: sched 2 tid 3 at 1000 user 110 system 110 runnable 330 made 960 dispatch 980 cpu 6 pri 47 base 31\n'
        samples = P['PLATFORM_REPORTS']['scheduler_samples']
        rows = samples(first + second + '\n--- snapshot discontinuity ---\n' + second)
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[1]['interval_us'], 900)
        self.assertEqual(rows[1]['previous_swap'], 1)
        self.assertIsNone(samples(first + '\n--- snapshot discontinuity ---\n' + second)[1]['interval_us'])

    def test_scheduler_accounting_and_capture_gaps(self):
        def sample(swap, at, user, system, runnable, tid=31):
            return (f'tl: sched {swap} tid {tid} at {at} user {user} system {system} runnable {runnable} '
                    f'made {at-40} dispatch {at-20} cpu 6 pri 47 base 31\n')

        first = sample(1, 100, 20, 10, 50)
        second = sample(2, 1100, 220, 110, 650)
        log = first + second + second + sample(3, 1200, 250, 120, 1200)
        log += '\n--- snapshot discontinuity ---\n' + sample(4, 2000, 300, 150, 1500)
        log += sample(5, 2100, 310, 160, 1580) + sample(6, 2200, 0, 0, 0, tid=32)
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = P['profile_counters'](folder, log)['scheduler']
            self.assertEqual(result['samples'], 6)
            self.assertEqual(result['threads'], 2)
            self.assertEqual(result['valid_intervals'], 2)
            self.assertEqual(result['runnable_wait']['max_ms'], .3)
            self.assertEqual(result['running']['max_ms'], .3)
            self.assertEqual(result['blocked']['max_ms'], .4)
            self.assertEqual(len((folder/'scheduler-samples.csv').read_text().splitlines()), 7)

    def test_touch_spi_cumulative_counters(self):
        log = ('tl: spi at 100 frames 1 bad 0 half 0 total 1600 max 1600\n'
               'tl: spi at 200000 frames 128 bad 3 half 1 total 230400 max 2500\n'
               '--- snapshot discontinuity ---\n'
               'tl: spi at 300000 frames 256 bad 6 half 10 total 1484800 max 12000\n')
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            report = P['profile_counters'](folder, log + log)['touch_spi']
            self.assertEqual(report['samples'], 3)
            self.assertEqual(report['half_us_seen'], [0, 1, 10])
            self.assertEqual(report['last']['bad'], 6)
            self.assertEqual(report['last']['half_us'], 10)
            self.assertEqual(report['successful_read_and_decode_mean_ms'], 5.8)
            self.assertEqual(report['successful_read_and_decode_max_ms'], 12)
            self.assertEqual(len((folder/'touch-spi.csv').read_text().splitlines()), 4)
            self.assertIsNone(P['profile_counters'](folder, 'tl: spi at 1 frames 0 bad 0 half 0 total 0 max 0\n'))
            old = P['profile_counters'](folder, 'tl: wi at 1 wakes 0 ceiling 0 escalated 0\n')
            self.assertNotIn('touch_spi', old)

    def test_producer_blocking_wait_attribution_and_deduplication(self):
        ipc = ('tl: stall b 54 tid 42 prev s 53 from 1000 at 40000 count 2 wait 1200 wake 32000 '
               'hint 2 result 0 by 23 msg 1/-33 src u/c/77/39971\n')
        timeout = ('tl: stall s 55 tid 42 prev b 54 from 2000 at 40000 count 1 wait 10000 wake 38000 '
                   'hint 3 result 1 by 0 msg 0/0\n')
        invalid = ('tl: stall b 56 tid 42 prev s 55 from 3000 at 40000 count 1 wait 41000 wake 42000 '
                   'hint 2 result 0 by 23 msg 1/10\n')
        slot = 'tl: slot 54 from 1100 until 4100 timeout 0\n'
        reversed_slot = 'tl: slot 56 from 5000 until 4000 timeout 1\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = P['profile_counters'](folder, ipc + timeout + ipc + invalid + slot + slot + reversed_slot)
            self.assertEqual(result['producer_blocking']['samples'], 2)
            self.assertEqual(result['producer_blocking']['longest_sleep']['max_ms'], 30.8)
            self.assertEqual(result['producer_blocking']['after_wake']['max_ms'], 8)
            self.assertEqual(result['producer_blocking']['by_block_hint']['2']['events'], 1)
            self.assertEqual(result['producer_blocking']['received_messages']['-33']['events'], 1)
            self.assertEqual(result['framebuffer_queue_waits']['samples'], 1)
            self.assertEqual(result['framebuffer_queue_waits']['duration']['max_ms'], 3)
            rows = list(csv.DictReader((folder/'producer-blocks.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['phase'], 'b')
            self.assertEqual(rows[0]['longest_sleep_us'], '30800')
            self.assertEqual(rows[0]['message_id'], '-33')
            self.assertEqual(rows[0]['waker_source'], 'user_task')
            self.assertEqual(rows[0]['last_source'], 'thread_call')
            self.assertEqual(rows[0]['last_waker_tid'], '77')
            self.assertEqual(rows[0]['after_last_wake_us'], '29')
            self.assertEqual(rows[1]['last_wake_us'], '')
            self.assertEqual(result['producer_blocking']['after_last_wake']['n'], 1)
            queue = list(csv.DictReader((folder/'framebuffer-queue-waits.csv').read_text().splitlines()))
            self.assertEqual(queue[0]['swap'], '54')
            self.assertEqual(queue[0]['wait_us'], '3000')

    def test_timer_wake_source(self):
        event = ('tl: stall s 54 tid 42 prev s 53 from 1000 at 40000 count 2 wait 1200 wake 32000 '
                 'hint 2 result 0 by 23 msg 0/0 src e/m/77/39971 tc 25\n')
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            P['profile_counters'](folder, event + event.replace('54', '55').replace('tc 25', 'tc -1'))
            rows = list(csv.DictReader((folder/'producer-blocks.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['waker_source'], 'kqueue_timer')
            self.assertEqual(rows[0]['last_source'], 'mach_timer')
            self.assertEqual(rows[0]['callback_to_wake_us'], '25')
            self.assertEqual(rows[1]['callback_to_wake_us'], '')

    def test_producer_metal_wait_checks_thread_interval_and_segment(self):
        stall = ('tl: stall b 54 tid 42 prev s 53 from 1000 at 40000 count 2 wait 1200 wake 32000 '
                 'hint 0 result 0 by 23 msg 0/0\n')
        lock = 'tl: metal-wait commit_lock tid 42 duration 31020 end 32100\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            def match(trace):
                P['profile_counters'](folder, trace + stall)
                return next(csv.DictReader((folder/'producer-blocks.csv').read_text().splitlines()))['metal_wait']
            self.assertEqual(match(lock * 2), 'commit_lock')
            self.assertEqual(match(lock.replace('42', '44')), '')
            self.assertEqual(match(lock.replace('31020', '30000')), '')
            self.assertEqual(match(lock + '\n--- snapshot discontinuity ---\n'), '')
            self.assertEqual(match(lock + lock.replace('commit_lock', 'queue_init')), '')

    def test_queue_sleep_overlap_and_reuse(self):
        stall = ('tl: stall s 145 tid 516 prev s 144 from 1000 at 40000 count 3 wait 1100 wake 35000 '
                 'hint 0 result 0 by 170 msg 0/0\n')
        slot = 'tl: slot 144 from 1050 until 35200 timeout 0\n'
        reuse = ('tl: reuse tid 80 sid 99 from 1200 until 5400 status 0\n'
                 'tl: reuse tid 81 from 4000 until 6000 status 1\n'
                 'tl: reuse tid 82 from 4000 until 1000 status 0\n')
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            report = P['profile_counters'](folder, (slot + stall + reuse) * 2)
            self.assertEqual(report['producer_blocking']['queue_overlaps'], 1)
            self.assertEqual(report['producer_blocking']['queue_overlap_duration']['max_ms'], 33.9)
            self.assertEqual(report['gpu_display_reuse']['samples'], 2)
            self.assertEqual(report['gpu_display_reuse']['duration']['max_ms'], 4.2)
            self.assertEqual(report['gpu_display_reuse']['failures'], 1)
            rows = list(csv.DictReader((folder/'gpu-display-reuse.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['sid'], '99')
            for other in (stall.replace('prev s', 'prev b'), stall.replace('144', '143'),
                          '\n--- snapshot discontinuity ---\n' + stall):
                result = P['profile_counters'](folder, slot + other)
                self.assertEqual(result['producer_blocking']['queue_overlaps'], 0)

    def test_reuse_sleep_requires_same_thread_segment_and_complete_interval(self):
        stall = ('tl: stall s 14 tid 521 prev s 13 from 1000 at 18000 count 2 wait 4020 wake 15900 '
                 'hint 0 result 0 by 97 msg 0/0\n')
        reuse = 'tl: reuse tid 521 sid 2 from 4000 until 16000 status 0\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = P['profile_counters'](folder, (reuse + stall) * 2)['producer_blocking']
            self.assertEqual(result['reuse_sleeps'], 1)
            self.assertEqual(result['reuse_sleep_duration']['max_ms'], 11.88)
            for other in (reuse.replace('521', '522'), reuse.replace('16000', '15800'),
                          reuse + '\n--- snapshot discontinuity ---\n'):
                result = P['profile_counters'](folder, other + stall)
                self.assertEqual(result['producer_blocking']['reuse_sleeps'], 0)

    def test_reuse_source_needs_one_read_and_prior_latch_before_copy(self):
        wait = 'tl: reuse tid 521 sid 2 from 1500 until 2600 status 0\n'
        read = ('tl: v 7 ready 1000 shown 1000 done 2700 queued 850 wait 0 depth 2\n'
                'tl: src 7 begin 2100 end 2500 layers 1 dirty 0 draw 380 mode helper band 2800 surf 2 fmt 0x1\n')
        prior = 'tl: l 6 at 2000 frame 20 source ctl_flush\n'
        with tempfile.TemporaryDirectory() as temp:
            def report(text):
                return P['profile_counters'](Path(temp), text)['gpu_display_reuse']
            result = report((read + prior + wait) * 2)
            self.assertEqual(result['after_read']['p50_ms'], .1)
            self.assertEqual(result['prior_latch_overlap_total_us'], 500)
            self.assertIsNone(report(read + wait + prior.replace('2000', '2550'))['prior_latch_overlap'])
            for other in (read.replace('surf 2', 'surf 1'), read + '\n--- snapshot discontinuity ---\n',
                          read + read.replace('2500', '2400'), read.replace('layers 1', 'layers 3')):
                self.assertIsNone(report(other + prior + wait)['after_read'])

    def test_presenter_fence_wait_breakdown(self):
        line = ('tl: display-fence swap 144 sid 71 fence 333 lock 40 gpu 32000 cache 8 status 1 at 100000\n')
        repeated = line * 2 + 'tl: display-fence swap 145 sid 72 fence 334 lock 1200 gpu 2 cache 0 status 1 at 102000\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            result = P['profile_counters'](folder, repeated)
            self.assertEqual(result['display_fence_waits']['samples'], 2)
            self.assertEqual(result['display_fence_waits']['gpu']['max_ms'], 32)
            self.assertEqual(result['display_fence_waits']['lock']['max_ms'], 1.2)
            rows = list(csv.DictReader((folder/'display-fence-waits.csv').read_text().splitlines()))
            self.assertEqual(rows[0]['swap'], '144')
            self.assertEqual(rows[0]['start_us'], '67952')

    def test_same_fence_overlap_excludes_lock_cache_and_log_gaps(self):
        display = 'tl: display-fence swap 54 sid 9 fence 33 lock 5000 gpu 8000 cache 3000 status 1 at 20000\n'
        entry = 'tl: F 7 98 fence 33 1000 at 15000\n'
        exit_line = 'tl: f 7 98 fence 12000 at 18000\n'
        gap = '\n--- snapshot discontinuity ---\n'
        with tempfile.TemporaryDirectory() as temp:
            def count(text):
                return P['profile_counters'](Path(temp), text)['display_fence_waits']['client_overlaps']
            self.assertEqual(count((entry + exit_line + display) * 2), 1)
            for other in (entry.replace('33', '34'), entry.replace('98', '99'), entry.replace('7 ', '8 '),
                          entry.replace('15000', '17000'), entry.replace('15000', '5000'), entry + gap):
                self.assertEqual(count(other + exit_line + display), 0)
            self.assertEqual(count(entry + exit_line + gap + display), 0)
            self.assertEqual(count(entry.replace('15000', '6000') + exit_line.replace('18000', '9000') + display), 0)

    def test_hardware_retire_pairs_only_with_exact_display_observation(self):
        display = 'tl: display-fence swap 54 sid 9 fence 33 lock 80 gpu 11000 cache 91 status 1 at 20000\n'
        retire = 'tl: display-retire swap 54 sid 9 fence 33 ring 7000 exec 3000 at 20000\n'
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            def report(trace):
                return P['profile_counters'](folder, trace)['display_fence_waits']
            observed = report((display + retire) * 2)
            self.assertEqual(observed['hardware_samples'], 1)
            self.assertEqual(observed['ring_wait']['max_ms'], 7)
            self.assertEqual(observed['execution']['max_ms'], 3)
            for other in (retire.replace('33', '34'), retire.replace('20000', '20100'),
                          '\n--- snapshot discontinuity ---\n' + retire, retire + retire.replace('3000', '4000')):
                self.assertEqual(report(display + other)['hardware_samples'], 0)

    def test_gpu_completion_windows(self):
        line = 'tl: eop at 1000 reads 41 reused 9 end\n'
        with tempfile.TemporaryDirectory() as temp:
            log = line * 2 + line.replace('1000', '2000') + line[:-5]
            report = P['profile_counters'](Path(temp), log)
            self.assertEqual(report['gpu_completion'], dict(windows=2, reads=82, reused=18))

    def test_presenter_fence_details_separate_pause_and_lock(self):
        line = ('tl: fence-detail swap 144 sid 71 checks 3 pauses 3 first 101000 last 102000 finish 103000 '
                'pause 4600 lock 1200\n')
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            report = P['profile_counters'](folder, line * 2)
            self.assertEqual(report['display_fence_details']['samples'], 1)
            self.assertEqual(report['display_fence_details']['pause']['max_ms'], 4.6)
            self.assertEqual(report['display_fence_details']['lock']['max_ms'], 1.2)

    def test_two_slot_handoff_precedes_previous_copy(self):
        log = ('tl: s 1 34 516 backboardd at 100\ntl: s 2 34 516 backboardd at 200\n'
               'tl: s 3 34 516 backboardd at 300\n'
               'tl: v 1 ready 400 shown 400 done 500 queued 120 wait 0 depth 2\n'
               'tl: v 2 ready 600 shown 600 done 700 queued 210 wait 0 depth 2\n'
               'tl: v 3 ready 800 shown 800 done 900 queued 510 wait 190 depth 2\n')
        split = P['K90']
        admissions = split['summary'].swap_admissions(log)
        self.assertEqual(admissions[2], (210, None, 2))
        row, = split['frames'](*split['parse'](log), 8333, admissions)
        self.assertEqual(row['P'], 90)
        self.assertEqual(row['blocked'], 190)
        self.assertNotIn(3, split['summary'].swap_admissions(log.replace('wait 190', 'wait 310')))
        cut = log.replace('tl: v 1', '\n--- snapshot discontinuity ---\ntl: v 1')
        self.assertEqual(split['summary'].swap_admissions(cut), {})

    def test_presenter_queue_measurement(self):
        frame = ('tl: s 7 34 516 backboardd at 100\n'
                 'tl: v 7 ready 400 shown 420 done 500 queued 120 capacity 2\n')
        sample = 'tl: pq 7 103 113 120 2 3 280 300 480 end\n'
        parse = P['K90']['summary'].swap_admissions
        for bad in (sample[:-4], sample.replace('120', '121'), sample.replace('280', '410'),
                    sample.replace('2 3', '1 3'), sample.replace('480', '510'),
                    sample + sample.replace('280', '290'), '\n--- snapshot discontinuity ---\n' + sample):
            details = {}
            self.assertEqual(parse(frame + bad, details)[7], (120, None, 2))
            self.assertFalse(details)
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'host.txt').write_text('')
            (folder / 'runtime-log-001.txt').write_text(frame + sample * 2 + 'tl: l 7 at 600 frame 2 source ctl_flush\n')
            queue = P['analyze'](folder)['dpu']['presenter_queue']
            self.assertEqual(queue['occupied']['2'], 1)
            self.assertEqual(queue['replacements'], 3)
            self.assertEqual(queue['lock']['max_ms'], .01)
            self.assertEqual(queue['residence']['max_ms'], .16)
            self.assertEqual(queue['surface_checks']['max_ms'], .1)
            self.assertEqual(queue['ctl_to_observation']['max_ms'], .12)

    def test_framebuffer_queue_summary_reads_new_and_legacy_counters(self):
        summary = P['K90']['summary']
        head = ('MiniIOMobileFramebuffer: 100 frames in 5000 ms (20 a second), 100 us each in the driver, '
                'after 200 us waiting for the GPU and, 10 of them, 3 us for the next refresh; ')
        current = (head + '8 swaps arrived to a full queue, 5 queued frames were replaced before display, '
                   '2 frames were lost; 1 swaps came a refresh late themselves\n')
        legacy = (head + '7 swaps waited for the frame before, 3 gave up; '
                  '2 swaps came a refresh late themselves\n')
        self.assertEqual(summary.window_list(current)[0]['beat'], ('10', '3', '8', '5', '2', '1'))
        self.assertEqual(summary.window_list(legacy)[0]['beat'], ('10', '3', '7', '0', '3', '2'))

    def test_profile_windows_and_inactive_vsync(self):
        log = ('tl: wi at 110 wakes 5 ceiling 3 escalated 1\n'
               'tl: display at 120 ticks 0 sent 0 missed 0 late 2 lost 1 mix 0\n'
               'tl: display at 140 ticks 0 sent 0 missed 0 late 2 lost 0 mix 0\n')
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            self.assertIsNone(P['profile_counters'](folder, ''))
            report = P['profile_counters'](folder, log + log)
            self.assertEqual(report['work_interval']['escalated'], 1)
            self.assertEqual(report['observed_window_losses'], 1)
            self.assertEqual(report['display']['late'], 2)
            self.assertNotIn('vsync_events', report)
            self.assertEqual(len((folder/'display-counters.csv').read_text().splitlines()), 3)
            event = 'tl: vsync due 100 fired 12100 missed 1 result e00002be\n'
            report = P['profile_counters'](folder, event + event)
            self.assertEqual(report['vsync_events']['send_errors'], 1)
            self.assertEqual(report['vsync_events']['lateness']['max_ms'], 12)
            move = 'tl: p 2 0 10 20 at 200\n'
            delivery = 'tl: i 2 posted 200 read 210 sent 260\n'
            self.assertIsNone(P['profile_counters'](folder, move + '--- snapshot discontinuity ---\n' + delivery))
            report = P['profile_counters'](folder, move + delivery + delivery)
            self.assertEqual(report['movement_delivery']['n'], 1)
            self.assertEqual(report['movement_delivery']['max_ms'], .06)

    def test_depth_competition_and_fifo_handoff(self):
        def wait(pid, start, end, fence=300):
            return (f'tl: D {pid} 2 target {fence} inflight 8 depth 8 at {start}\n'
                    f'tl: d {pid} 2 target {fence} {end-start} at {end}\n')

        scene = dict(status='complete', gpu={}, begin_us=50, end_us=400)
        log = (wait(1, 100, 200) + wait(2, 120, 260) + wait(3, 140, 180) + wait(4, 160, 220, 301)
               + wait(5, 260, 400) + wait(1, 500, 600) + wait(3, 560, 590)
               + '--- snapshot discontinuity ---\n'
               + wait(2, 540, 570) + 'tl: admission 0 start 101 head 160 end 200 status 0\n'
               + 'tl: admission 1 start 201 head 205 end 222 status 0x1\n')
        result = P['K90_HITCH']['gpu_depth_report'](log, [scene], P['describe'])
        self.assertEqual(result['waits'], 8)
        self.assertEqual(scene['gpu']['depth']['waits'], 5)
        self.assertEqual(result['cross_process_groups'], 2)
        self.assertEqual(scene['gpu']['depth']['cross_process_groups'], 1)
        self.assertEqual(result['max_processes'], 3)
        self.assertEqual(result['contended']['total']['max_ms'], .099)
        self.assertEqual(result['contended']['failures'], 1)

    def test_latch_before_read_requires_contiguous_source_and_latch(self):
        frame = ('tl: v 2 ready 100 shown 100 done 900 queued 75 wait 0 depth 2\n'
                 'tl: src 2 begin 350 end 550 layers 1 dirty 0 draw 170 mode helper band 2800\n')
        latch = 'tl: l 1 at 320 frame 10 source ctl_flush\n'
        def group(log):
            return P['dpu_report'](log, [dict(swap=2, source_mode='helper', ready_us=100)], {})['by_mode']['helper']
        match = group((latch + frame) * 2)
        self.assertEqual(match['continuous_pairs'], 1)
        self.assertEqual(match['ready_to_source']['p95_ms'], .25)
        self.assertEqual(match['prior_latch_before_read_200us']['p50_ms'], .22)
        self.assertIsNone(group(latch.replace('320', '700') + frame)['prior_latch_before_read_200us'])
        self.assertEqual(group(latch + '\n--- snapshot discontinuity ---\n' + frame)['continuous_pairs'], 0)

    def test_early_video_boundaries(self):
        pair = 'tl: nv12 19 begin 100 end 300 released 321 ui 5000\n'
        log = pair * 2 + pair.replace('begin 100', 'begin 360') + pair.replace('ui 5000', 'ui 305')
        log += pair.replace('released 321', 'released 299') + pair[:-6]
        report = P['dpu_report'](log, [], {})
        self.assertEqual(report['prepared_while_pending'], 0)
        early = report['early_video']
        self.assertEqual(early['samples'], 1)
        self.assertEqual(early['copy']['max_ms'], .2)
        self.assertEqual(early['release']['max_ms'], .021)
        self.assertEqual(early['release_to_ui']['max_ms'], 4.679)

    def test_dpu_prior_latch_and_overlap(self):
        log = ('fb dpu: slots=3 ctl=0 pipes=0x3 intf=1 qseed=0 stride=5088 rows=2800\n'
               'tl: dpu 11 begin 120 end 250 retired 300\n'
               'tl: dpu 12 begin 400 end 800 retired 700\n'
               'fb dpu: swap 13 lost waiting for 12\n'
               'fb dpu: swap 14 lost resuming refresh\n')
        frames = [dict(swap=n, source_mode='helper', ready_us=100) for n in (10, 11, 12)]
        frames[0].update(submit_us=30, queued_us=44, queue_depth=2, queue_wait_us=0)
        report = P['dpu_report'](log + log, frames, {10: (300, 1), 11: (98, 2)})
        self.assertEqual(report['queue_depth_samples'], {'1': 0, '2': 1})
        self.assertEqual(report['submit_to_queued']['max_ms'], .014)
        self.assertEqual(report['config']['slots'], 3)
        self.assertIsNone(report['config']['mix_capable'])
        rejected = P['dpu_report'](log + 'fb dpu: mix rejected reason=ctl-owner index=2\n', [], {})
        self.assertEqual(rejected['config']['mix_rejection'], {'reason': 'ctl-owner', 'index': 2})
        for enabled in (0, 1):
            profile = P['dpu_report'](log + f'fb dpu: mix={enabled} fetch=0x30000', [], {})
            self.assertIs(profile['config']['mix_capable'], bool(enabled))
        self.assertIsNone(report['config']['offscreen_stride'])
        padded = P['dpu_report'](log.replace('rows=2800', 'rows=2800 offscreen=5120'), [], {})
        self.assertEqual(padded['config']['offscreen_stride'], 5120)
        self.assertEqual(report['prepared_while_pending'], 1)
        self.assertEqual(report['after_draw_to_prior_latch']['max_ms'], .05)
        self.assertEqual(report['timed_out'], 1)
        self.assertEqual(report['refresh_failures'], 1)
        self.assertEqual(report['by_mode']['helper']['paired'], 2)
        self.assertEqual(report['by_mode']['helper']['observed_latches'], 1)
        self.assertEqual(report['by_mode']['helper']['prior_latch_at_least_200us_after_ready']['n'], 1)
        self.assertIsNone(P['dpu_report']('', [], {})['config'])

    def test_mixed_motion_counts_a_frame_once_and_requires_movement(self):
        log = ('tl: p 1 0 0 30000 at 100\ntl: p 2 0 40000 30000 at 10000\ntl: p 3 0 40000 30000 at 50000\n'
               'tl: b 10 34 501 backboardd at 20100\n')
        frame = dict(swap=10, latch_observed_us=25100, latch_interval_us=25000, latch_panel_ticks=3,
                     submit_us=21100, ready_us=22000, copy_begin_us=22001, copy_end_us=23000)
        with tempfile.TemporaryDirectory() as temp:
            report = P['mixed_motion'](log, [frame, dict(frame, latch_observed_us=50000)], Path(temp))
            detail = (Path(temp)/'motion-long-frames.csv').read_text().splitlines()
            self.assertEqual(len(detail), 2)
            self.assertIn('horizontal,100,25100,3,,before_begin,20000,', detail[1])
        self.assertEqual(report['contacts'], {'horizontal': 1})
        self.assertEqual(report['movement']['horizontal']['three_or_more_beats'], 1)
        self.assertEqual(report['longest_stage_for_three_or_more_beats'], {'before_begin': 1})
        second = log.replace(' 0 ', ' 1 ')
        both = P['mixed_motion'](log + second, [frame])
        self.assertEqual(list(both['movement']), ['multi'])
        self.assertEqual(both['movement']['multi']['valid_panel_intervals'], 1)
        partial = second.replace('at 100\n', 'at 5000\n').replace('at 50000', 'at 20000')
        mixed = P['mixed_motion'](log + partial, [frame])['movement']
        self.assertNotIn('horizontal', mixed)
        self.assertEqual(mixed['multi']['longest_stage_for_three_or_more_beats'], {'before_begin': 1})
        broken = log.replace('tl: p 3', '--- snapshot discontinuity ---\ntl: p 3')
        self.assertIsNone(P['mixed_motion'](broken, [frame]))

    def test_latch_observed_during_following_frame(self):
        log = ('tl: p 1 0 0 30000 at 100\ntl: p 2 0 40000 30000 at 10000\ntl: p 3 0 40000 30000 at 50000\n'
               'tl: b 10 34 501 backboardd at 1200\n')
        frame = dict(swap=10, latch_observed_us=25100, latch_interval_us=25000, latch_panel_ticks=3,
                     submit_us=2100, ready_us=2200, copy_begin_us=2201, copy_end_us=3000)
        following = dict(swap=11, ready_us=25097, latch_interval_us=None)
        motion = P['mixed_motion'](log, [frame, following])['movement']['horizontal']
        self.assertEqual(motion['longest_stage_for_three_or_more_beats'], {'copy_to_latch': 1})
        self.assertEqual(motion['copy_to_latch_after_next_ready']['max_ms'], .003)

    def test_cleanup_failure_survives_successful_mount(self):
        mount = 'ace6-ufs: Data mounted reused=1 marker=1\n'
        line = 'ace6-ufs: retired temp batches=68 removed=3073 error=30\n'
        data = P['data_report'](line + mount)
        self.assertTrue(data['mounted'])
        self.assertEqual(data['retired_temp'], dict(batches=68, removed=3073, error=30))
        self.assertEqual(data['failure'], line.strip())
        self.assertIsNone(P['data_report'](mount)['retired_temp'])
        self.assertIsNone(P['data_report'](line.replace('error=30', 'error=0'))['failure'])
        self.assertIsNotNone(P['data_report']('ace6-ufs: retired temp open error=5')['failure'])

    def test_gpu_vote_ack_uses_distinct_valid_events(self):
        line = 'tl: gx 4 to 14 start 10000 ack 10564 early 1 touch 1 age 6411\n'
        log = line * 2 + line.replace('10564', '9999') + line.replace('early 1', 'early 0').replace('10564', '10400')
        report = P['gpu_vote_report'](log)
        self.assertEqual(report['vote_to_ack']['n'], 2)
        self.assertEqual(report['early_touch_vote_to_ack']['mean_ms'], .564)
        self.assertEqual(report['last_touch_age_at_vote']['mean_ms'], 6.411)

    def test_hwsched_upvote_ack_has_no_touch_attribution(self):
        line = 'tl: gx 4 to 14 start 40283004 ack 40283572 hwsched=1 seq=38\n'
        log = line * 2 + line.replace('40283572', '40283003')
        report = P['gpu_vote_report'](log)
        self.assertEqual(report['vote_to_ack']['n'], 1)
        self.assertEqual(report['vote_to_ack']['mean_ms'], .568)
        self.assertIsNone(report['early_touch_vote_to_ack'])

    def test_touch_bursts_require_prior_history_and_one_vote(self):
        before = 'tl: p 3 2 120 160 at 100\n'
        burst = ('tl: p 1 2 110 120 at 300100\ntl: p 1 3 140 100 at 301100\n'
                 'tl: gx 4 to 9 start 305100 ack 305600 early 0 touch 1 age 4000\n'
                 'tl: gx 9 to 14 start 308100 ack 308600 early 1 touch 1 age 7000\n')
        report = P['gpu_vote_report'](before + burst)
        self.assertEqual(report['first_touch_to_upvote']['n'], 1)
        self.assertEqual(report['first_touch_to_upvote']['mean_ms'], 5)
        gap = P['gpu_vote_report'](before + '\n--- snapshot discontinuity ---\n' + burst)
        self.assertIsNone(gap['first_touch_to_upvote'])

    def test_pipeline_overlap_requires_one_gesture_and_segment(self):
        first = ('tl: s 8 34 22 backboardd at 1000\n'
                 'tl: v 8 ready 6000 shown 6000 done 7000\n')
        second = ('tl: s 9 34 22 backboardd at 5000\n'
                  'tl: l 8 at 15001 frame 44 source ctl_flush\n'
                  'tl: v 9 ready 15000 shown 15000 done 16000\n')
        scene = dict(status='complete', actions=[dict(begin_us=1000, end_us=16000)], display={})
        P['scene_pipeline'](first + second, [scene])
        sample = scene['display']['pipeline']
        self.assertEqual(sample['submit_to_ready']['mean_ms'], 10)
        self.assertEqual(sample['prior_frame_overlap']['mean_ms'], 2)
        self.assertEqual(sample['remaining_to_ready']['mean_ms'], 8)
        self.assertEqual(sample['presentation']['mean_ms'], 1)
        P['scene_pipeline'](first + '\n--- snapshot discontinuity ---\n' + second, [scene])
        self.assertIsNone(scene['display']['pipeline']['prior_frame_overlap'])
        scene['actions'][0]['begin_us'] += 1
        P['scene_pipeline'](first + second, [scene])
        self.assertIsNone(scene['display']['pipeline']['prior_frame_overlap'])

    def test_video_draw_breakdown_needs_matching_layers_and_span(self):
        line = 'tl: src 1 begin 10 end 90 layers 6 dirty 0 draw 73 mode blend_helper band 720\n'
        spans = P['K90_HITCH']['source_spans']
        shown = {1: (0, 5, 95)}
        self.assertEqual(spans(line * 2, shown)[1], {1: (0, 73, 7, 'blend_helper', 720)})
        hardware = line.replace('blend_helper', 'blend_dpu')
        self.assertEqual(spans(hardware, shown)[1][1][3], 'blend_dpu')
        for mode in ('rgb_dpu', 'rgb_hybrid'):
            rgb = hardware.replace('blend_dpu', mode).replace('layers 6', 'layers 9')
            self.assertEqual(spans(rgb, shown)[1][1][3], mode)
            self.assertFalse(spans(rgb.replace('layers 9', 'layers 1'), shown)[1])
        self.assertFalse(spans(line.replace('layers 6', 'layers 2'), shown)[1])
        self.assertFalse(spans(line.replace('73', '81'), shown)[1])
        self.assertFalse(spans(line + line.replace('73', '71'), shown)[1])
        yuv = line.replace('layers 6', 'layers 2').replace('blend_helper', 'yuv_inline')
        self.assertEqual(spans(yuv, shown)[1][1][3], 'yuv_inline')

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
                'ACE6-RAMLOG 42\ntl: v 1 ready 100 shown 100 done 105\n'
                'tl: D 1 2 target 300 inflight 8 depth 8 at 110\n')
            packet = ('ACE6-RAMLOG 42\nACE6-XNU-EXIT\n\n--- live tail ---\n'
                      'tl: d 1 2 target 300 180 at 290\n'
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
            self.assertEqual(report['gpu_depth']['waits'], 0)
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
            self.assertEqual(cluster['failed_reads'], 1)
            self.assertEqual(cluster['cl5_skipped'], 0)
            self.assertEqual(cluster['mismatched_reads'], 1)
            self.assertEqual(cluster['max_read_khz'], 2841600)
            self.assertEqual(cluster['accepted_changes'], 1)
            self.assertEqual(cluster['limited_samples'], 1)
            self.assertEqual(cluster['refused_samples'], 1)
            self.assertEqual(cpu['placement_windows'], 1)
            self.assertIsNone(cpu['cores'][1]['mean_pct'])
            self.assertEqual(cpu['cores'][6]['mean_pct'], 50)
            for name in ('samples', 'changes', 'cores'):
                self.assertTrue((folder/f'cpu-{name}.csv').is_file())

    def test_sleeping_cluster_does_not_count_as_firmware_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'host.txt').write_text('')
            (folder/'usb-123.log').write_text(
                'direct: cpu 1 at 100 busy 0 request 1017600 read 0 limit 3283200 '
                'ceiling 3283200 temp 531 boosts 0 battery -273 refused 0 cl5 1\n')
            cluster = P['analyze'](folder)['cpu']['clusters'][1]
            self.assertEqual(cluster['valid_reads'], 0)
            self.assertEqual(cluster['cl5_skipped'], 1)
            self.assertEqual(cluster['failed_reads'], 0)

    def test_cpu_registration_from_live_usb(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'host.txt').write_text('')
            partial = 'GenericARMPE: 7 of 8 processors are running (RRRRRRRu: R running, u not yet): '
            (folder/'runtime-log-initial.txt').write_text(partial + 'looked at again each second\n')
            tail = folder/'usb-123.log'
            tail.write_text(partial + 'given up, the system does not sleep\n')
            result = P['analyze'](folder)
            self.assertEqual(result['snapshots'], 2)
            registration = result['cpu']['registration']
            self.assertEqual(registration['running'], 7)
            self.assertTrue(registration['timed_out'])
            self.assertFalse(registration['scheduler_ready'])
            tail.write_text('GenericARMPE: all 8 processors are running (RRRRRRRR): the scheduler is told\n')
            self.assertTrue(P['analyze'](folder)['cpu']['registration']['scheduler_ready'])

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
        partial = line.split('queue')[0] + 'quetl: f 1 2 fence 7777 at 4444\n'
        recovered, = P['metal_windows'](partial)
        self.assertEqual(recovered['commits'], 1)
        self.assertIsNone(recovered['fence_sum_us'])
        self.assertIsNone(recovered['total_sum_us'])
        self.assertEqual(P['metal_windows'](line + partial), [row])
        self.assertEqual(P['metal_windows'](partial + line), [row])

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
