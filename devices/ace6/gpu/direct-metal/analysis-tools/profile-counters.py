"""Summarize platform counters and input timings in the kernel clock domain."""
import re
from bisect import bisect_left, bisect_right


def scheduler_samples(text):
    fields = ['swap', 'tid', 'time_us', 'user_us', 'system_us', 'runnable_us',
              'made_us', 'dispatch_us', 'cpu', 'priority', 'base_priority']
    pattern = (r'tl: sched (\d+) tid (\d+) at (\d+) user (\d+) system (\d+) runnable (\d+) '
               r'made (\d+) dispatch (\d+) cpu (\d+) pri (-?\d+) base (-?\d+)\b')
    rows = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        prior = {}
        samples = sorted({tuple(map(int, match)) for match in re.findall(pattern, segment)}, key=lambda row: row[2])
        for values in samples:
            row = dict(zip(fields, values))
            row.update(previous_swap=None, previous_time_us=None, interval_us=None,
                       running_us=None, runnable_wait_us=None, blocked_us=None)
            before = prior.get(row['tid'])
            if before:
                wall = row['time_us'] - before['time_us']
                running = row['user_us'] + row['system_us'] - before['user_us'] - before['system_us']
                runnable = row['runnable_us'] - before['runnable_us']
                # Different accounting reads can differ by a few microseconds.
                # Keep inconsistent intervals absent and retain every raw sample.
                if wall > 0 and 0 <= running <= runnable <= wall:
                    row.update(previous_swap=before['swap'], previous_time_us=before['time_us'],
                               interval_us=wall, running_us=running,
                               runnable_wait_us=runnable-running, blocked_us=wall-runnable)
            prior[row['tid']] = row
            # Overlapping capture segments may repeat a sample at the new
            # segment's beginning. Keep its already-observed valid interval.
            if values not in rows or row['interval_us'] is not None:
                rows[values] = row
    return sorted(rows.values(), key=lambda row: (row['time_us'], row['tid']))


def scheduler_counters(folder, text, describe, write_csv):
    ordered = scheduler_samples(text)
    if not ordered:
        return None
    write_csv(folder/'scheduler-samples.csv', list(ordered[0]), ordered)
    waits = [row['runnable_wait_us'] for row in ordered if row['runnable_wait_us'] is not None]
    return dict(samples=len(ordered), threads=len({row['tid'] for row in ordered}),
                valid_intervals=len(waits), runnable_wait=describe(waits),
                running=describe([row['running_us'] for row in ordered if row['running_us'] is not None]),
                blocked=describe([row['blocked_us'] for row in ordered if row['blocked_us'] is not None]))


SLOT_WAIT = re.compile(r'tl: slot (\d+) from (\d+) until (\d+) timeout ([01])\b')
REUSE_WAIT = re.compile(r'tl: reuse tid (\d+)(?: sid (\d+))? from (\d+) until (\d+) status (\d+)\b')
METAL_WAIT = re.compile(r'tl: metal-wait (\w+) tid (\d+) duration (\d+) end (\d+)\b')


def producer_blocking_counters(folder, text, describe, write_csv):
    """Attribute long producer intervals to their longest scheduler sleep."""
    pattern = (r'tl: stall ([bs]) (\d+) tid (\d+) prev ([bs]) (\d+) from (\d+) at (\d+) '
               r'count (\d+) wait (\d+) wake (\d+) hint (\d+) result (-?\d+) by (\d+) msg ([01])/(-?\d+)\b'
               r'(?: src ([iuckem])/([iuckem])/(\d+)/(\d+)\b(?: tc (-?\d+)\b)?)?')
    sources = {'i': 'interrupt', 'u': 'user_task', 'c': 'thread_call', 'k': 'kernel_thread',
               'e': 'kqueue_timer', 'm': 'mach_timer'}
    # The longest sleep after SwapEnd N appears at the next checkpoint of
    # that thread. An overlapping SwapBegin on another thread is not evidence.
    values = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        slots = {}
        reuse = {}
        metal = {}
        for kind, tid, duration, end in METAL_WAIT.findall(segment):
            duration, end = int(duration), int(end)
            if 0 < duration <= end:
                metal.setdefault(tid, set()).add((kind, end - duration, end))
        for tid, _, start, end, _ in REUSE_WAIT.findall(segment):
            reuse.setdefault(tid, set()).add((int(start), int(end)))
        for swap, start, end, _ in SLOT_WAIT.findall(segment):
            if int(end) >= int(start):
                slots.setdefault(swap, set()).add((int(start), int(end)))
        for match in re.findall(pattern, segment):
            queues, writers, waits = values.setdefault(match, (set(), set(), set()))
            if match[3] == 's':
                queues.update(slots.get(match[4], ()))
            # Match only the producer's own sleep within a single wait. A
            # simultaneous wait on a different thread cannot explain it.
            sleep_start, sleep_end = int(match[8]), int(match[9])
            writers.update((a, b) for a, b in reuse.get(match[2], ())
                           if a <= sleep_start < sleep_end <= b)
            waits.update((kind, a, b) for kind, a, b in metal.get(match[2], ())
                         if a <= sleep_start < sleep_end <= b)
    rows = []
    for entry, (candidates, writers, waits) in values.items():
        (phase, swap, tid, previous_phase, previous_swap, start, end, count,
         wait, wake, hint, result, waker, received, message, source, last_source, last_tid, last, callback) = entry
        start, end, wait, wake = map(int, (start, end, wait, wake))
        sleep = wake - wait
        after_wake = end - wake
        if end < start or wait < start or wake < wait or wake > end:
            continue
        final = int(last) if last and wake <= int(last) <= end else None
        overlap = [min(wake, b) - max(wait, a) for a, b in candidates
                   if start <= a <= b <= end and max(wait, a) < min(wake, b)]
        metal_kind, metal_start, metal_end = next(iter(waits)) if len(waits) == 1 else (None, None, None)
        rows.append(dict(phase=phase, swap=int(swap), tid=int(tid), previous_phase=previous_phase,
                         previous_swap=int(previous_swap), start_us=start, end_us=end,
                         interval_us=end-start, wake_count=int(count), wait_us=int(wait), wake_us=int(wake),
                         longest_sleep_us=sleep, after_wake_us=after_wake, block_hint=int(hint),
                         wait_result=int(result), waker_tid=int(waker), received_message=int(received),
                         waker_source=sources.get(source), last_source=sources.get(last_source) if final is not None else None,
                         last_waker_tid=int(last_tid) if final is not None else None, last_wake_us=final,
                         callback_to_wake_us=int(callback) if callback and int(callback) >= 0 else None,
                         after_last_wake_us=end-final if final is not None else None,
                         message_id=int(message), queue_overlap_us=overlap[0] if len(overlap) == 1 else None,
                         reuse_sleep_us=sleep if len(writers) == 1 else None,
                         metal_wait=metal_kind, metal_start_us=metal_start, metal_end_us=metal_end))
    if not rows:
        return None
    rows.sort(key=lambda row: (row['start_us'], row['tid'], row['swap']))
    write_csv(folder/'producer-blocks.csv', list(rows[0]), rows)
    by_hint = {}
    messages = {}
    for row in rows:
        hint = str(row['block_hint'])
        bucket = by_hint.setdefault(hint, {'events': 0, 'sleep_us': [], 'after_wake_us': []})
        bucket['events'] += 1
        bucket['sleep_us'].append(row['longest_sleep_us'])
        bucket['after_wake_us'].append(row['after_wake_us'])
        if row['received_message']:
            message = str(row['message_id'])
            bucket = messages.setdefault(message, {'events': 0, 'sleep_us': []})
            bucket['events'] += 1
            bucket['sleep_us'].append(row['longest_sleep_us'])
    for bucket in by_hint.values():
        bucket['longest_sleep'] = describe(bucket.pop('sleep_us'))
        bucket['after_wake'] = describe(bucket.pop('after_wake_us'))
    for bucket in messages.values():
        bucket['longest_sleep'] = describe(bucket.pop('sleep_us'))
    overlaps = [row['queue_overlap_us'] for row in rows if row['queue_overlap_us'] is not None]
    reuse_sleeps = [row['reuse_sleep_us'] for row in rows if row['reuse_sleep_us'] is not None]
    return dict(samples=len(rows), intervals=describe([row['interval_us'] for row in rows]),
                reuse_sleeps=len(reuse_sleeps), reuse_sleep_duration=describe(reuse_sleeps),
                queue_overlaps=len(overlaps), queue_overlap_duration=describe(overlaps),
                longest_sleep=describe([row['longest_sleep_us'] for row in rows]),
                after_wake=describe([row['after_wake_us'] for row in rows]),
                after_last_wake=describe([r['after_last_wake_us'] for r in rows if r['last_wake_us'] is not None]),
                by_block_hint=by_hint, received_messages=messages)


def framebuffer_queue_waits(folder, text, describe, write_csv):
    """Measure time spent waiting for a framebuffer queue slot at SwapEnd."""
    values = sorted(set(tuple(map(int, match)) for match in SLOT_WAIT.findall(text)))
    rows = [dict(swap=swap, start_us=start, end_us=end, wait_us=end-start, timed_out=timeout)
            for swap, start, end, timeout in values if end >= start]
    if not rows:
        return None
    rows.sort(key=lambda row: (row['start_us'], row['swap']))
    write_csv(folder/'framebuffer-queue-waits.csv', list(rows[0]), rows)
    waits = [row['wait_us'] for row in rows]
    return dict(samples=len(rows), timed_out=sum(row['timed_out'] for row in rows),
                duration=describe(waits))


def display_reuse_sources(text):
    """Pair a writer with one single-layer read inside the same capture segment."""
    frame = re.compile(r'tl: v (\d+) ready (\d+) shown \d+ done (\d+) queued (\d+) ')
    source = re.compile(r'tl: src (\d+) begin (\d+) end (\d+) layers 1 dirty \d+ draw \d+ '
                        r'mode (?:helper|inline|dpu) band \d+ surf (\d+)\b')
    latch = re.compile(r'tl: l (\d+) at (\d+) frame \d+ source ctl_flush\b')
    matches = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        waits = REUSE_WAIT.findall(segment)
        if not any(sid for _, sid, *_ in waits):
            continue
        frames = {int(n): (int(ready), int(done), int(queued)) for n, ready, done, queued in frame.findall(segment)}
        latches = {int(n): int(stamp) for n, stamp in latch.findall(segment)}
        reads = {}
        for fields in source.findall(segment):
            swap, begin, end, sid = map(int, fields)
            if swap not in frames:
                continue
            ready, done, queued = frames[swap]
            if queued <= ready <= begin <= end <= done:
                reads.setdefault(sid, []).append((end, swap, ready, begin))
        for events in reads.values():
            events.sort()
        for fields in waits:
            tid, sid, start, end, status = (int(value or 0) for value in fields)
            if status or not sid or end < start:
                continue
            events = reads.get(sid, [])
            first = bisect_left(events, (start,))
            last = bisect_left(events, (end + 1,))
            for read_end, swap, ready, begin in events[first:last]:
                prior = latches.get(swap - 1)
                overlap = None
                if prior is not None and ready + 200 <= prior <= begin and start < prior:
                    overlap = prior - max(ready, start)
                key = tid, sid, start, end, status
                matches.setdefault(key, set()).add((swap, end - read_end, overlap))
    return {key: next(iter(events)) for key, events in matches.items() if len(events) == 1}


def display_reuse_waits(folder, text, describe, write_csv):
    """Measure GPU submissions waiting on a reserved display backing."""
    samples = {(int(tid), int(sid or 0), int(start), int(end), int(status))
               for tid, sid, start, end, status in REUSE_WAIT.findall(text)}
    sources = display_reuse_sources(text) if samples else {}
    rows = []
    for sample in sorted(samples, key=lambda item: (item[2], item[0])):
        tid, sid, start, end, status = sample
        if end < start:
            continue
        swap, wake, overlap = sources.get(sample, (None, None, None))
        rows.append(dict(tid=tid, sid=sid, start_us=start, end_us=end, wait_us=end-start, status=status,
                         read_swap=swap, after_read_us=wake, prior_latch_overlap_us=overlap))
    if not rows:
        return None
    write_csv(folder/'gpu-display-reuse.csv', list(rows[0]), rows)
    overlaps = [row['prior_latch_overlap_us'] for row in rows if row['prior_latch_overlap_us'] is not None]
    return dict(samples=len(rows), failures=sum(row['status'] != 0 for row in rows),
                after_read=describe([row['after_read_us'] for row in rows if row['after_read_us'] is not None]),
                prior_latch_overlap=describe(overlaps), prior_latch_overlap_total_us=sum(overlaps),
                duration=describe([row['wait_us'] for row in rows]))


def display_fence_details(folder, text, describe, write_csv):
    """Separate GPU pause time from lock reacquisition on slow presenter fences."""
    pattern = (r'tl: fence-detail swap (\d+) sid (\d+) checks (\d+) pauses (\d+) first (\d+) last (\d+) '
               r'finish (\d+) pause (\d+) lock (\d+)\b')
    samples = {tuple(map(int, match)) for match in re.findall(pattern, text)}
    fields = ['swap', 'sid', 'checks', 'pauses', 'first_unfinished_us', 'last_unfinished_us',
              'first_finished_us', 'pause_us', 'lock_us']
    rows = [dict(zip(fields, sample)) for sample in sorted(samples, key=lambda item: (item[6], item[0], item[1]))]
    if not rows:
        return None
    write_csv(folder/'display-fence-details.csv', fields, rows)
    return dict(samples=len(rows), pause=describe([row['pause_us'] for row in rows]),
                lock=describe([row['lock_us'] for row in rows]))


def client_fence_intervals(segment):
    """Pair the post-lock F entry with the same ioctl's slow return."""
    pattern = r'tl: ([Ff]) (\d+) (\d+) fence (\d+)(?: (\d+))? at (\d+)\b'
    pending, intervals = {}, {}
    for kind, pid, tid, value, patience, stamp in re.findall(pattern, segment):
        key = pid, tid
        end = int(stamp)
        if kind == 'F' and patience:
            pending[key] = int(value), end
        elif kind == 'f' and not patience:
            fence, start = pending.pop(key, (0, 0))
            # The duration starts before gpuLockIoctl. Exclude time spent
            # acquiring that lock. Independent us truncations can differ by one.
            if fence and end - int(value) - 1 <= start < end:
                intervals.setdefault(fence, []).append((start, end))
    return intervals


def display_fence_waits(folder, text, describe, write_csv):
    """Separate presenter lock, GPU fence and cache-maintenance time for each displayed surface."""
    pattern = (r'tl: display-fence swap (\d+) sid (\d+) fence (\d+) lock (\d+) gpu (\d+) '
               r'cache (\d+) status ([01]) at (\d+)\b')
    samples = {}
    hardware = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        displays = re.findall(pattern, segment)
        if not displays:
            continue
        clients = client_fence_intervals(segment)
        retire = {}
        for match in re.findall(r'tl: display-retire swap (\d+) sid (\d+) fence (\d+) '
                                r'ring (\d+) exec (\d+) at (\d+)\b', segment):
            swap, sid, fence, ring, execution, at = map(int, match)
            retire.setdefault((swap, sid, fence, at), set()).add((ring, execution))
        for match in displays:
            sample = tuple(map(int, match))
            swap, sid, fence, _, gpu_us, cache_us, status, end_us = sample
            end = end_us - cache_us
            start = end - gpu_us
            # Several clients can overlap the same display wait. Count it once.
            overlaps = any(max(start, a) < min(end, b) for a, b in clients.get(fence, ()))
            samples[sample] = overlaps or samples.get(sample, False)
            observed = retire.get((swap, sid, fence, end_us))
            if status and fence and observed:
                hardware.setdefault(sample, set()).update(observed)
    fields = ['swap', 'sid', 'fence', 'lock_us', 'gpu_us', 'cache_us', 'status', 'end_us',
              'total_us', 'start_us', 'client_overlap', 'ring_wait_us', 'execution_us']
    rows = []
    for sample, overlaps in samples.items():
        swap, sid, fence, lock_us, gpu_us, cache_us, status, end_us = sample
        measured = hardware.get(sample, ())
        ring, execution = next(iter(measured)) if len(measured) == 1 else (None, None)
        total_us = lock_us + gpu_us + cache_us
        rows.append(dict(swap=swap, sid=sid, fence=fence, lock_us=lock_us, gpu_us=gpu_us,
                         cache_us=cache_us, status=status, end_us=end_us, total_us=total_us,
                         start_us=end_us - total_us, client_overlap=int(overlaps),
                         ring_wait_us=ring, execution_us=execution))
    if not rows:
        return None
    rows.sort(key=lambda row: (row['end_us'], row['swap'], row['sid']))
    write_csv(folder/'display-fence-waits.csv', fields, rows)
    return dict(samples=len(rows), failures=sum(row['status'] != 1 for row in rows),
                client_overlaps=sum(samples.values()),
                hardware_samples=sum(row['execution_us'] is not None for row in rows),
                ring_wait=describe([row['ring_wait_us'] for row in rows if row['ring_wait_us'] is not None]),
                execution=describe([row['execution_us'] for row in rows if row['execution_us'] is not None]),
                total=describe([row['total_us'] for row in rows]),
                lock=describe([row['lock_us'] for row in rows]),
                gpu=describe([row['gpu_us'] for row in rows]),
                cache=describe([row['cache_us'] for row in rows]))


def motion_scheduler_counters(folder, text, long_frames, describe, write_csv):
    """Pair pre-Begin movement gaps with the same thread's preceding frame."""
    targets = {row['swap']: row for row in long_frames if row['longest'] == 'before_begin'}
    matched = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        draws, latches = {}, {}
        deliveries = sorted({int(sent) for posted, read, sent in re.findall(
            r'tl: i 2 posted (\d+) read (\d+) sent (\d+)\b', segment)
            if int(posted) <= int(read) <= int(sent)})
        for swap, ready, start, end in set(re.findall(
                r'tl: v (\d+) ready (\d+) shown (\d+) done (\d+)\b', segment)):
            if int(ready) <= int(start) <= int(end):
                draws.setdefault(int(swap), set()).add(int(end))
        for swap, at in set(re.findall(r'tl: l (\d+) at (\d+) frame \d+ source ctl_flush\b', segment)):
            latches.setdefault(int(swap), set()).add(int(at))
        for sample in scheduler_samples(segment):
            target = targets.get(sample['swap'])
            if not target or sample['interval_us'] is None or not (
                    target['start_us'] <= sample['time_us'] <= target['end_us']):
                continue
            row = dict(swap=sample['swap'], previous_swap=sample['previous_swap'], tid=sample['tid'],
                       begin_sample_us=sample['time_us'], previous_begin_sample_us=sample['previous_time_us'],
                       pre_us=target['before_begin_us'], interval_us=sample['interval_us'],
                       running_us=sample['running_us'], runnable_wait_us=sample['runnable_wait_us'],
                       blocked_us=sample['blocked_us'])
            for name, events in (('copy_end', draws), ('latch_observed', latches)):
                times = events.get(sample['previous_swap'], set())
                at = next(iter(times)) if len(times) == 1 else None
                valid = at is not None and sample['previous_time_us'] <= at <= sample['time_us']
                row['previous_' + name + '_us'] = at if valid else None
                row['after_previous_' + name + '_us'] = sample['time_us'] - at if valid else None
            row.update(observed_moves_after_previous_latch=None, first_observed_move_sent_us=None,
                       last_observed_move_sent_us=None, after_first_observed_move_delivery_us=None,
                       after_last_observed_move_delivery_us=None)
            latch = row['previous_latch_observed_us']
            if latch is not None:
                first = bisect_left(deliveries, latch)
                end = bisect_right(deliveries, sample['time_us'])
                row['observed_moves_after_previous_latch'] = end - first
                if first < end:
                    row.update(first_observed_move_sent_us=deliveries[first],
                               last_observed_move_sent_us=deliveries[end - 1],
                               after_first_observed_move_delivery_us=sample['time_us'] - deliveries[first],
                               after_last_observed_move_delivery_us=sample['time_us'] - deliveries[end - 1])
            matched[sample['swap']] = row
    if not matched:
        return None
    rows = sorted(matched.values(), key=lambda row: row['begin_sample_us'])
    write_csv(folder/'motion-scheduler.csv', list(rows[0]), rows)
    report = dict(matched_pre_begin_frames=len(rows))
    for name in ('running', 'runnable_wait', 'blocked', 'after_previous_copy_end', 'after_previous_latch_observed',
                 'after_first_observed_move_delivery', 'after_last_observed_move_delivery'):
        report[name] = describe([row[name + '_us'] for row in rows if row[name + '_us'] is not None])
    report['frames_with_observed_move_delivery_after_latch'] = sum(
        row['first_observed_move_sent_us'] is not None for row in rows)
    return report


def input_service_counters(folder, text, describe, write_csv):
    phases = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        previous = None
        for phase, at in sorted(set(re.findall(r'tl: input phase ([a-z-]+) at (\d+)\b', segment)),
                                key=lambda item: int(item[1])):
            stamp = int(at)
            row = dict(phase=phase, time_us=stamp, previous_phase=previous[0] if previous else None,
                       elapsed_us=stamp-previous[1] if previous else None)
            key = phase, stamp
            if key not in phases or previous:
                phases[key] = row
            previous = phase, stamp
    batches = sorted(set(tuple(map(int, row)) for row in re.findall(
        r'tl: input batch at (\d+) read (\d+) count (\d+) skipped (\d+) batches (\d+) samples (\d+)\b', text)))
    fields = ['end_us', 'read_us', 'count', 'skipped_moves', 'batches', 'samples']
    rows = [dict(zip(fields, row)) for row in batches if row[0] >= row[1] and 1 <= row[2] <= 64 and
            0 <= row[3] <= row[2] and row[4] > 0 and row[5] >= row[2]]
    report = {}
    if phases:
        ordered = sorted(phases.values(), key=lambda row: row['time_us'])
        write_csv(folder/'input-service-phases.csv', list(ordered[0]), ordered)
        report['phase_markers'] = len(ordered)
        report['observed_phases'] = ordered
    if rows:
        write_csv(folder/'input-batches.csv', fields, rows)
        report['batch_markers'] = len(rows)
        report['largest_observed_batch'] = max(row['count'] for row in rows)
        report['observed_skipped_moves'] = sum(row['skipped_moves'] for row in rows)
        report['batch_processing'] = describe([row['end_us'] - row['read_us'] for row in rows])
    return report or None


def display_worker_counters(folder, text, describe, write_csv):
    """Retain per-worker times and sampled CPUs, including older fixed-share logs."""
    pattern = (r'tl: src (\d+) begin (\d+) end (\d+) layers \d+ dirty \d+ draw (\d+) '
               r'mode (helper|blend_helper|yuv_helper|blend_dpu|rgb_dpu|rgb_hybrid|dpu) band \d+ surf \d+ fmt \S+ '
               r'p (\d+)@(\d+) h (\d+)@(\d+) top \d+/\d+ clk \d+([^\r\n]*)')
    candidates = {}
    for match in re.finditer(pattern, text):
        swap, begin, end, draw = map(int, match.groups()[:4])
        mode = match[5]
        presenter, pcpu, helper, hcpu = map(int, match.groups()[5:9])
        if begin > end or max(presenter, helper) > draw or not max(presenter, helper):
            continue
        if max(pcpu, hcpu) >= 8:
            continue
        pieces = (None, None, None)
        suffix = match[10].strip()
        if suffix:
            detail = re.fullmatch(r'pieces (\d+)/(\d+)/(\d+)', suffix)
            if not detail:
                continue
            pieces = tuple(map(int, detail.groups()))
            if not pieces[2] or pieces[0] + pieces[1] > pieces[2]:
                continue
        key = (swap, begin, end)
        candidates.setdefault(key, set()).add((draw, mode, presenter, pcpu, helper, hcpu, *pieces))
    rows = []
    for (swap, begin, end), samples in sorted(candidates.items(), key=lambda item: item[0][1]):
        if len(samples) != 1:
            continue
        draw, mode, presenter, pcpu, helper, hcpu, ppieces, hpieces, total = next(iter(samples))
        rows.append(dict(swap=swap, begin_us=begin, end_us=end, draw_us=draw, mode=mode,
                         presenter_us=presenter, presenter_cpu=pcpu, helper_us=helper, helper_cpu=hcpu,
                         cluster_pair='same' if (pcpu < 6) == (hcpu < 6) else 'different',
                         difference_us=abs(presenter-helper), presenter_pieces=ppieces,
                         helper_pieces=hpieces, total_pieces=total))
    if not rows:
        return None
    write_csv(folder/'display-workers.csv', list(rows[0]), rows)
    groups = {}
    for mode in sorted({row['mode'] for row in rows}):
        groups[mode] = {}
        for pair in ('same', 'different'):
            group = [row for row in rows if row['mode'] == mode and row['cluster_pair'] == pair]
            measured = [row for row in group if row['total_pieces'] is not None]
            groups[mode][pair] = dict(frames=len(group),
                difference=describe([row['difference_us'] for row in group]),
                draw=describe([row['draw_us'] for row in group]),
                imbalance_at_least_30_percent=sum(row['difference_us'] >=
                    .3 * max(row['presenter_us'], row['helper_us']) for row in group),
                piece_samples=len(measured),
                first_two_piece_counts_differ=sum(row['presenter_pieces'] != row['helper_pieces'] for row in measured))
    return dict(samples=len(rows), by_mode=groups)


def display_stage_counters(folder, text, write_csv):
    """Count complete, unambiguous presenter windows once across USB snapshots."""
    pattern = (r'tl: stage at (\d+) mode (native|blend_dpu|rgb_dpu|rgb_hybrid) frames (\d+) '
               r'partial (\d+) matched (\d+) bytes (\d+) dpu (\d+) cpu (\d+)(?: inset (\d+))? end\b')
    windows = {}
    for match in re.finditer(pattern, text):
        key = int(match[1]), match[2]
        windows.setdefault(key, set()).add(tuple(map(int, match.groups('0')[2:])))
    fields = ['frames', 'partial_frames', 'matched_pitch_frames', 'staged_bytes',
              'dpu_layer_pixels', 'cpu_layer_pixels', 'inset_video_frames']
    rows, groups = [], {}
    for (stamp, mode), samples in sorted(windows.items()):
        if len(samples) != 1:
            continue
        values = next(iter(samples))
        frames, partial, matched, staged, dpu, cpu, inset = values
        if not frames or not staged or max(partial, matched, inset) > frames or (inset and mode != 'blend_dpu'):
            continue
        if (mode == 'native') != (dpu == 0) or (mode == 'rgb_hybrid') != (cpu > 0):
            continue
        rows.append(dict(time_us=stamp, mode=mode, **dict(zip(fields, values))))
        group = groups.setdefault(mode, dict.fromkeys(fields, 0))
        for field, value in zip(fields, values):
            group[field] += value
    if not rows:
        return None
    write_csv(folder/'display-staging.csv', list(rows[0]), rows)
    return dict(samples=len(rows), by_mode=groups)


def profile_counters(folder, text, describe, write_csv):
    """Keep cumulative counters distinct from fStatLost, reset after each display window."""
    work = sorted(set(tuple(map(int, row)) for row in re.findall(
        r'tl: wi at (\d+) wakes (\d+) ceiling (\d+) escalated (\d+)\b', text)))
    display = sorted(set(tuple(map(int, row)) for row in re.findall(
        r'tl: display at (\d+) ticks (\d+) sent (\d+) missed (\d+) late (\d+) lost (\d+) mix ([01])\b', text)))
    summary = {}
    completions = set(re.findall(r'tl: eop at (\d+) reads (\d+) reused (\d+) end\b', text))
    if completions:
        summary['gpu_completion'] = dict(windows=len(completions),
                                         reads=sum(int(row[1]) for row in completions),
                                         reused=sum(int(row[2]) for row in completions))
    workers = display_worker_counters(folder, text, describe, write_csv)
    if workers:
        summary['display_workers'] = workers
    staging = display_stage_counters(folder, text, write_csv)
    if staging:
        summary['display_staging'] = staging
    input_service = input_service_counters(folder, text, describe, write_csv)
    if input_service:
        summary['input_service'] = input_service
    schedule = scheduler_counters(folder, text, describe, write_csv)
    if schedule:
        summary['scheduler'] = schedule
    producer = producer_blocking_counters(folder, text, describe, write_csv)
    if producer:
        summary['producer_blocking'] = producer
    queue_waits = framebuffer_queue_waits(folder, text, describe, write_csv)
    if queue_waits:
        summary['framebuffer_queue_waits'] = queue_waits
    reuse = display_reuse_waits(folder, text, describe, write_csv)
    if reuse:
        summary['gpu_display_reuse'] = reuse
    display_fences = display_fence_waits(folder, text, describe, write_csv)
    if display_fences:
        summary['display_fence_waits'] = display_fences
    fence_details = display_fence_details(folder, text, describe, write_csv)
    if fence_details:
        summary['display_fence_details'] = fence_details
    spi = sorted(set(tuple(map(int, row)) for row in re.findall(
        r'tl: spi at (\d+) frames (\d+) bad (\d+) half (\d+) total (\d+) max (\d+)\b', text)))
    # These are cumulative successful report timings since boot, including
    # transport and decode. A rate change does not restart the counters.
    fields = ['time_us', 'frames', 'bad', 'half_us', 'total_us', 'max_us']
    spi_rows = [dict(zip(fields, row)) for row in spi if row[1] > 0 and row[4] >= row[5]]
    if spi_rows:
        for row in spi_rows:
            row['mean_us'] = round(row['total_us'] / row['frames'], 3)
        write_csv(folder/'touch-spi.csv', list(spi_rows[0]), spi_rows)
        last = spi_rows[-1]
        summary['touch_spi'] = dict(samples=len(spi_rows), last=last,
                                    half_us_seen=sorted({row['half_us'] for row in spi_rows}),
                                    successful_read_and_decode_mean_ms=round(last['mean_us'] / 1000, 3),
                                    successful_read_and_decode_max_ms=round(last['max_us'] / 1000, 3))
    # The same input line can appear twice. Keep kernel timestamps only,
    # without touch coordinates. Pair movement and delivery within a segment.
    deliveries = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        moves = set(re.findall(r'tl: p 2 \d+ \d+ \d+ at (\d+)\b', segment))
        for stamp, read, sent in re.findall(r'tl: i 2 posted (\d+) read (\d+) sent (\d+)\b', segment):
            if stamp not in moves:
                continue
            posted, read, sent = int(stamp), int(read), int(sent)
            if posted <= read <= sent:
                deliveries[posted, read, sent] = dict(posted_us=posted, read_us=read, sent_us=sent,
                                                     to_read_us=read-posted, to_send_us=sent-read, total_us=sent-posted)
    if deliveries:
        rows = [deliveries[key] for key in sorted(deliveries)]
        write_csv(folder/'motion-delivery.csv', list(rows[0]), rows)
        summary['movement_delivery'] = describe([row['total_us'] for row in rows])
    if work:
        fields = ['time_us', 'wakes', 'ceiling', 'escalated']
        write_csv(folder/'cpu-work-intervals.csv', fields, [dict(zip(fields, row)) for row in work])
        summary['work_interval'] = dict(zip(fields, work[-1]))
    if display:
        fields = ['time_us', 'ticks', 'sent', 'missed', 'late', 'window_lost', 'mix_capable']
        write_csv(folder/'display-counters.csv', fields, [dict(zip(fields, row)) for row in display])
        summary['display'] = dict(zip(fields, display[-1]))
        summary['observed_window_losses'] = sum(row[5] for row in display)
    events = sorted(set((int(due), int(fired), int(missed), int(result, 16))
                        for due, fired, missed, result in re.findall(
                            r'tl: vsync due (\d+) fired (\d+) missed (\d+) result ([0-9a-fA-F]+)\b', text)))
    if events:
        fields = ['due_us', 'fired_us', 'missed', 'result']
        write_csv(folder/'vsync-events.csv', fields, [dict(zip(fields, row)) for row in events])
        summary['vsync_events'] = dict(send_errors=sum(status != 0 for _, _, _, status in events),
                                      lateness=describe([fired - due for due, fired, _, _ in events if fired >= due]))
    return summary or None



def dpu_report(text, frames, latches, describe):
    """Count observed CTL retirements. A delayed read can include scheduling time."""
    setup = re.search(r'fb dpu: slots=(\d+) ctl=(\d+) pipes=(0x[\da-fA-F]+) intf=(\d+) '
                      r'qseed=([01]) stride=(\d+) rows=(\d+)\b(?: offscreen=(\d+)\b)?', text)
    config = None
    if setup:
        slots, ctl, pipes, intf, scaler, stride, rows = (int(v, 0) for v in setup.groups()[:7])
        config = dict(slots=slots, ctl=ctl, pipes=pipes, intf=intf, qseed_capable=bool(scaler),
                      stride=stride, rows=rows, offscreen_stride=int(setup[8]) if setup[8] else None)
        mix = re.search(r'fb dpu: mix=([01])\b', text)
        config['mix_capable'] = bool(int(mix[1])) if mix else None
        reject = re.search(r'fb dpu: mix rejected reason=([a-z0-9-]+) index=(\d+)\b', text)
        if reject:
            config['mix_rejection'] = dict(reason=reject[1], index=int(reject[2]))
    lost = set(re.findall(r'fb dpu: swap (\d+) lost waiting for (\d+)\b', text))
    refresh_failures = set(re.findall(r'fb dpu: swap (\d+) lost resuming refresh\b', text))
    prepared = {tuple(map(int, match)) for match in re.findall(
        r'tl: dpu (\d+) begin (\d+) end (\d+) retired (\d+)\b', text)}
    waits = [retired - end for _, begin, end, retired in prepared if begin <= end <= retired]
    # Each record is self-contained. A reader release can precede the UI
    # copy even when the CTL observation is absent from this snapshot.
    early = {tuple(map(int, match)) for match in re.findall(
        r'tl: nv12 (\d+) begin (\d+) end (\d+) released (\d+) ui (\d+)\b', text)}
    video = [(end - begin, released - end, ui - released) for _, begin, end, released, ui in early
             if begin <= end <= released <= ui]
    admissions = [row for row in frames if row.get('queue_depth') and row.get('submit_us') is not None
                  and row.get('queued_us') is not None and row['queued_us'] >= row['submit_us']]
    depth = {str(n): sum(row['queue_depth'] == n for row in admissions) for n in (1, 2)}
    measured = [row for row in admissions if row.get('consumed_us') is not None]
    queue = dict(samples=len(measured),
                 occupied={str(i): sum(r['queue_occupied'] == i for r in measured) for i in range(3)},
                 replacements=sum(r['queue_replacements'] for r in measured),
                 lock=describe([r['queue_locked_us'] - r['queue_lock_start_us'] for r in measured]),
                 residence=describe([r['consumed_us'] - r['queued_us'] for r in measured]),
                 surface_checks=describe([r['ready_us'] - r['surface_check_us'] for r in measured]),
                 ctl_to_observation=describe([latches[r['swap']][0] - r['ctl_programmed_us'] for r in measured
                                              if r['ctl_programmed_us'] and r['swap'] in latches
                                              and latches[r['swap']][0] >= r['ctl_programmed_us']]))
    by_mode = {}
    for row in frames:
        mode = row['source_mode']
        if not mode:
            continue
        group = by_mode.setdefault(mode, dict(frames=0, observed_latches=0, paired=0, prior_latch_us=[]))
        group['frames'] += 1
        if row['swap'] in latches and latches[row['swap']][0] >= row['ready_us']:
            group['observed_latches'] += 1
        previous = latches.get(row['swap'] - 1)
        if previous:
            group['paired'] += 1
            delay = previous[0] - row['ready_us']
            if delay >= 200:
                group['prior_latch_us'].append(delay)
    for group in by_mode.values():
        group['prior_latch_at_least_200us_after_ready'] = describe(group.pop('prior_latch_us'))
    return dict(config=config, by_mode=by_mode, prepared_while_pending=len(waits),
                early_video=dict(samples=len(video), copy=describe([v[0] for v in video]),
                                 release=describe([v[1] for v in video]),
                                 release_to_ui=describe([v[2] for v in video])),
                queue_depth_samples=depth, presenter_queue=queue,
                submit_to_queued=describe([row['queued_us'] - row['submit_us'] for row in admissions]),
                after_draw_to_prior_latch=describe(waits), timed_out=len(lost),
                refresh_failures=len(refresh_failures))
