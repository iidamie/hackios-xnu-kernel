#!/usr/bin/env python3
"""Summarize a verified resident run. Never infer panel FPS from USB samples."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import runpy


BOOT = runpy.run_path(str(Path(__file__).with_name('test-resident-ramboot.py')))
PHASES = ('previous', 'clear', 'objects', 'plan', 'cache', 'copy', 'verify', 'submit', 'finish')


def records(log, prefix):
    for line in log.splitlines():
        if prefix in line:
            # v124 could fill the console line buffer immediately after
            # vm-clean, joining the next message without a newline.
            fields = line.partition(prefix)[2].split('ACE6 ', 1)[0]
            yield {key: int(number) for key, number in re.findall(
                r'(?:^|\s)([a-zA-Z-]+)=(-?\d+)(?=\b|gpu2-|MiniIOMobileFramebuffer)', fields)}


def progress_window(log, start_ms=95000, end_ms=136000):
    """Take the first 5s samples at each boundary. Always print actual window."""
    samples = [r for r in records(log, 'ACE6 DESKTOP GPU PROGRESS ')
               if 'elapsed-ms' in r and 'retired' in r]
    first = next((s for s in samples if s['elapsed-ms'] >= start_ms), None)
    last = next((s for s in samples if s['elapsed-ms'] >= end_ms), None)
    if not first or not last or last['elapsed-ms'] <= first['elapsed-ms'] or last['retired'] < first['retired']:
        return None
    delta = last['retired'] - first['retired']
    return dict(start_ms=first['elapsed-ms'], end_ms=last['elapsed-ms'], retired=delta,
                retired_per_second=round(delta * 1000 / (last['elapsed-ms'] - first['elapsed-ms']), 3))


def pending_after_writeback(log):
    """Lower bound across consecutive observations of a single completed fence."""
    longest = dict(fence=None, span_ms=0)
    start = None
    for row in records(log, 'ACE6 DESKTOP GPU PROGRESS '):
        if not {'submitted-fence', 'memptr-fence', 'submits', 'retired', 'elapsed-ms'} <= row.keys():
            start = None
            continue
        fence = row['submitted-fence']
        if row['memptr-fence'] != fence or row['submits'] <= row['retired']:
            start = None
            continue
        if not start or start['submitted-fence'] != fence:
            start = row
        span = row['elapsed-ms'] - start['elapsed-ms']
        if span > longest['span_ms']:
            longest = dict(fence=fence, span_ms=span)
    return longest


def summarize(folder):
    log = (folder / 'returned-log.txt').read_text(encoding='utf8', errors='replace')
    before, marker, after = log.partition(BOOT['GPU_SERVICE_EXIT'])
    if not marker:
        raise ValueError('GPU service exit missing')
    host = (folder / 'host.txt').read_text(encoding='utf8', errors='replace')
    frames = json.loads((folder / 'xnu-frames.json').read_text())
    gpu = [f for f in frames if f['source'] == 'gpu-handoff' and f['layers'] and f['layers'][0]['layer'] == 0]
    tokens = {(f['layers'][0]['pid'], f['layers'][0]['metal_completion_token']) for f in gpu}
    # Completion tokens restart when backboardd restarts. Preserve the
    # separate streams even when a later desktop looks healthy again.
    streams = Counter(f['layers'][0]['pid'] for f in gpu)
    baseline = re.search(r'Post-gesture frame baseline sequence=(\d+)', host)
    fresh = [f for f in gpu if baseline and f['sequence'] > int(baseline[1]) and f['layers'][0]['fresh']
             and not f['layers'][0]['repeated_gpu_handoff']]
    summary = dict(run=folder.name, retirement=BOOT['verify_desktop_retirement'](log),
                   sources=Counter(f['source'] for f in frames), gpu_tokens=len(tokens),
                   gpu_samples_by_pid=streams,
                   gpu_pixel_hashes=len({f['rgb565_sha256'] for f in gpu}),
                   flip_requests=sum(f['flip_requested'] for f in frames),
                   post_gesture_fresh_samples=len(fresh),
                   post_gesture_distinct_pixels=len({f['rgb565_sha256'] for f in fresh}),
                   post_gesture_span_s=round((fresh[-1]['kernel_nanoseconds'] - fresh[0]['kernel_nanoseconds']) / 1e9, 3) if fresh else None,
                   gpu_work_window=progress_window(before),
                   pending_after_writeback=pending_after_writeback(before),
                   runtime_failure=BOOT['desktop_return_event'](before, re.compile(BOOT['DESKTOP_FAILURE'])),
                   after_exit_device_lost='DeviceLost' in after or 'device lost:' in after,
                   fence_timeouts=before.count('ACE6 DESKTOP FENCE TIMEOUT'),
                   crashes=Counter(re.findall(r'hakios: crash ([\w.-]+)\[\d+\] signal ', before)),
                   log_bytes=(folder / 'returned-log.txt').stat().st_size)
    summary['bo_pool'] = pool_summary(log)
    mappings = list(records(log, 'ACE6 DESKTOP MAPPINGS '))
    if mappings:
        summary['mapped_objects'] = mapping_summary(mappings)
    autonomous = list(records(log, 'ACE6 DESKTOP AUTONOMOUS '))
    if autonomous:
        final = autonomous[-1]
        if final['worker'] + final['submit'] > final['total'] or final['total'] != summary['retirement']['completed']:
            raise ValueError('Autonomous completion counts inconsistent with final retirement')
        summary['autonomous'] = final
    costs = list(records(log, 'ACE6 DESKTOP SUBMIT US '))
    if costs:
        last = costs[-1]
        if last['n'] != summary['retirement']['submits']:
            raise ValueError('Final timing count differs from drain')
        summary['mean_submit_phase_us'] = {key: last[key] for key in PHASES}
        summary['sum_of_mean_phases_us'] = sum(summary['mean_submit_phase_us'].values())
        summary['bytes'] = submission_bytes(log, last)
    return summary


def pool_summary(log):
    # Failure logging is sampled at powers of two. A missing count in
    # between is not a successful allocation or an exact failure total.
    pool = list(records(log, 'ACE6 DESKTOP POOL '))
    setup = next((r for r in pool if 'reserve-mib' in r), None)
    if not setup:
        return None
    reserved = setup['reserve-mib']
    result = dict(target_mib=setup['target-mib'], reserved_mib=reserved,
                  write_combined=bool(setup['wc']))
    end = next((r for r in reversed(pool) if 'retire' in r), None)
    if reserved or end:
        if not end or end['bytes'] != reserved << 20 or not 0 <= end['peak'] <= end['bytes']:
            raise ValueError('Desktop BO pool size or peak inconsistent with reservation')
        result.update(peak_bytes=end['peak'], hits=end['hits'], fallback=end['fallback'])
    before = log.partition(BOOT['GPU_SERVICE_EXIT'])[0]
    result['failure_lower_bounds'] = {}
    for stage in ('object-slots', 'backing', 'window'):
        failures = list(records(before, f'ACE6 DESKTOP BO stage={stage} '))
        if failures:
            result['failure_lower_bounds'][stage] = max(r['failure'] for r in failures)
    return result


def submission_bytes(log, timing):
    counts = list(records(log, 'ACE6 DESKTOP SUBMIT BYTES '))
    last = counts[-1] if counts else timing
    if last['n'] != timing['n']:
        raise ValueError('Submission timing and byte counts differ')
    return {key: last[key] for key in ('cleared', 'copied', 'vm-clean')}


def mapping_summary(rows):
    capacity = rows[0]['capacity']
    if capacity <= 0 or any(r['capacity'] != capacity or not 0 <= r['peak'] <= capacity for r in rows):
        raise ValueError('Inconsistent desktop mapping counts')
    peak = max(r['peak'] for r in rows)
    return dict(peak=peak, capacity=capacity, above_v123_limit=peak > 1024,
                peak_mapped_bytes=max(r['mapped-bytes'] for r in rows),
                peak_window_end=max(r['window-end'] for r in rows))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runs', nargs='+', type=Path)
    args = parser.parse_args()
    print(json.dumps([summarize(folder) for folder in args.runs], indent=2))
