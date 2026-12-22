#!/usr/bin/env python3
"""Report K90 swap timelines captured through the Ace 6 USB ring, including gaps."""
from pathlib import Path
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter
import csv
import io
import json
import re
import runpy

HERE = Path(__file__).resolve().parent
K90_TOOLS = HERE / 'analysis-tools'
K90 = runpy.run_path(str(K90_TOOLS / 'frame-split.py'))
K90_HITCH = runpy.run_path(str(K90_TOOLS / 'hitch.py'))
K90_UI = runpy.run_path(str(K90_TOOLS / 'ui-fps.py'))
PLATFORM_REPORTS = runpy.run_path(str(K90_TOOLS / 'profile-counters.py'))
PAUSE = K90['PAUSE_US']


def snapshot_paths(folder):
    paths = list(folder.glob('runtime-log-*.txt'))
    paths.extend(folder.glob('usb-[0-9]*.log'))
    return sorted(paths, key=lambda p: (p.stat().st_mtime_ns, p.name))


def snapshots(folder, paths=None):
    if paths is None:
        paths = snapshot_paths(folder)
    text, gaps = '', []
    for path in paths:
        chunk = path.read_bytes().decode('utf8', 'replace').replace('\r', '')
        cut = K90['summary'].overlap(text, chunk)
        if text and not cut:
            gaps.append(path.name)
            text += '\n--- snapshot discontinuity ---\n'
        text += chunk[cut:]
    return text, gaps


def describe(us):
    if not us:
        return None
    return {**{f'p{p}_ms': round(K90['q'](us, p/100) / 1000, 3) for p in (50, 90, 95, 99)},
            'n': len(us), 'mean_ms': round(sum(us) / len(us) / 1000, 3), 'max_ms': round(max(us)/1000, 3)}


def rates(intervals):
    moving = [x for x in intervals if x < PAUSE]
    return dict(intervals=describe(intervals), active=describe(moving),
                active_fps=round(1e6*len(moving)/sum(moving), 2) if moving else None,
                fps_including_pauses=round(1e6*len(intervals)/sum(intervals), 2) if intervals else None,
                pauses=len(intervals)-len(moving), over_33ms=sum(x > 33333 for x in moving))


def latch_pacing(samples):
    """Panel ticks for consecutive latches in the fixed 120 Hz scenario plan."""
    beat_us = 1e6 / 120
    counts = Counter()
    for row in samples:
        elapsed, beats = row['latch_interval_us'], row.get('latch_panel_ticks')
        # Match K90 hitch.py's tolerance for latch observation and clock error.
        if beats and abs(beats * beat_us - elapsed) <= beat_us + elapsed * 0.01:
            counts[beats] += 1
    return dict(panel_hz=120, observed_intervals=len(samples), valid_panel_intervals=sum(counts.values()),
                one_beat=counts[1], two_beats=counts[2], three_or_more_beats=sum(n for k, n in counts.items() if k >= 3),
                longest_beats=max(counts, default=None),
                at_least_25ms=sum(row['latch_interval_us'] >= 25000 for row in samples),
                at_least_50ms=sum(row['latch_interval_us'] >= 50000 for row in samples))


def write_csv(path, fields, rows):
    # Allow replay while an unchanged CSV is open in a spreadsheet viewer.
    fp = io.StringIO(newline='')
    out = csv.DictWriter(fp, fields)
    out.writeheader()
    out.writerows(rows)
    data = fp.getvalue().encode('utf8')
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def transfer(host):
    start = re.search(r"([\d.]+) fastboot.exe ACE6RAM01 \('oem', 'ramdisk'\)", host)
    ends = re.findall(r"([\d.]+) fastboot.exe ACE6RAM01 \('getvar', 'root-bytes'\)\s+root-bytes: (\w+)", host)
    if not start or not ends:
        return None
    elapsed = float(ends[-1][0]) - float(start[1])
    if elapsed <= 0:
        return None
    size = int(ends[-1][1], 16)
    return dict(chunks=len(ends), bytes=size, seconds=round(elapsed, 3),
                effective_mib_s=round(size/(1 << 20)/elapsed, 2))


def hardware_samples(text):
    samples = []
    pattern = (r'direct: sample at (\d+) MHz (\d+) changes (\d+) temp_valid ([01]) '
               r'tenths (-?\d+) swaps (\d+)')
    for stamp, mhz, changes, valid, temp, swaps in re.findall(pattern, text):
        samples.append(dict(time_us=int(stamp), gpu_mhz=int(mhz), frequency_changes=int(changes),
                            gpu_c=int(temp)/10 if valid == '1' else None, swaps=int(swaps)))
    return samples


def writeback_samples(text):
    # One observation every 8 MiB across all file vnodes. Count each sample
    # once even when two USB windows contain the same log line.
    pattern = (r'ace6-ufs: file sample=(\d+) ino=(\d+) vid=(\d+) logical=(\d+) '
               r'submitted=(\d+) opener=([^\r\n]+)')
    seen = set()
    nodes = {}
    for sample, ino, vid, logical, submitted, opener in re.findall(pattern, text):
        if sample in seen:
            continue
        seen.add(sample)
        node = nodes.setdefault((ino, vid), dict(inode=int(ino), vid=int(vid), samples=0,
                                                logical=0, submitted=0, first_opener=opener))
        node['samples'] += 1
        node['logical'] = max(node['logical'], int(logical))
        node['submitted'] = max(node['submitted'], int(submitted))
    if not seen:
        return None
    return dict(samples=len(seen), highest_sequence=max(map(int, seen)),
                top=sorted(nodes.values(), key=lambda node: node['samples'], reverse=True)[:12])


def data_report(text):
    retired = re.search(r'ace6-ufs: retired temp (?:(?:batches=(\d+) removed=(\d+))|open) error=(\d+)', text)
    if 'ace6-ufs: Data ' not in text and not retired:
        return None
    cleanup = None
    if retired:
        cleanup = dict(batches=int(retired[1] or 0), removed=int(retired[2] or 0), error=int(retired[3]))
    identity = re.search(r'ace6-ufs: Data uuid_crc=([0-9a-fA-F]{8}) xid=(\d+)', text)
    mounted = re.search(r'ace6-ufs: Data mounted reused=([01]) marker=1', text)
    snapshots = re.findall(r'ace6-ufs: Data writes=(\d+) bytes=(\d+) flushes=(\d+) errors=(\d+)', text)
    counters = dict(zip(('writes', 'bytes', 'flushes', 'errors'), map(int, snapshots[-1]))) if snapshots else None
    failure = re.search(r'ace6-ufs: Data (?:failed|identity rejected)[^\n]*|/private/var: xid [^\n]*BROKEN[^\n]*', text)
    if cleanup and cleanup['error']:
        failure = failure or retired
    sync = re.search(r'ace6-ufs: Data sync us=(\d+) push=(-?\d+) commit=(-?\d+)', text)
    sync_result = dict(zip(('us', 'push', 'commit'), map(int, sync.groups()))) if sync else None
    if sync and (sync_result['push'] or sync_result['commit']):
        failure = failure or sync
    handback = re.search(r'ace6-ufs: Data exit flush=(-?\d+) xid=(\d+) restored=([01])', text)
    exit_io = None
    if handback:
        exit_io = dict(flush=int(handback[1]), xid=int(handback[2]), restored=handback[3] == '1')
        if exit_io['flush'] or not exit_io['xid'] or not exit_io['restored']:
            failure = failure or handback
    stats = re.findall(r'ace6-ufs: APFS flushes=(\d+) direct_bytes=(\d+) fsyncs=(\d+)', text)
    apfs = dict(zip(('flushes', 'direct_bytes', 'fsyncs'), map(int, stats[-1]))) if stats else None
    return dict(uuid_crc32=identity[1].lower() if identity else None, initial_xid=int(identity[2]) if identity else None,
                mounted=bool(mounted), reused=mounted[1] == '1' if mounted else None,
                failure=failure[0] if failure else None, last_io=counters, last_apfs=apfs, exit_sync=sync_result,
                exit_io=exit_io, retired_temp=cleanup, writeback=writeback_samples(text))


def ufs_report(text):
    # A RAM boot and a controller handback can both succeed with no Darwin partition.
    lines = list(dict.fromkeys(re.findall(r'(?:ace6-ufs: |PLQ110 UFS )[^\n]*', text)))
    if not lines:
        return None
    capacity = re.search(r'ace6-ufs: capacity blocks=(\d+) block_size=4096', text)
    gpt = re.search(r'ace6-ufs: GPT verified blocks=(\d+) entries=(\d+) used=(\d+) darwin=(\d+)\+(\d+)', text)
    restore = re.search(r'ace6-ufs: (?:RAM root, controller|Data exit flush=-?\d+ xid=\d+) restored=([01])\b', text)
    header = re.search(r'ace6-ufs: System header crc=([\da-fA-F]{8})\b', text)
    node = re.search(r'ace6-ufs: /dev/ufs_darwin read-only APFS blocks=(\d+)', text)
    image = re.search(r'its image id: ([^\r\n]+)', text)
    switched = re.search(r'hakios: /flash is the root now, the one before it on (/private/(?:preboot|ramboot)): (-?\d+)', text)
    # init logs the successful sysctl even when kernel printf is absent from the USB ring.
    init_root = re.search(r'\[ ok \] the system image is the root, the RAM part of the boot on (/private/(?:preboot|ramboot))', text)
    mount = switched or init_root
    # The driver emits cumulative counters at intervals. USB tails may overlap.
    counters = re.findall(r'ace6-ufs: requests=(\d+) blocks=(\d+) bytes=(\d+) errors=(\d+)', text)
    last_io = dict(zip(('requests', 'blocks', 'bytes', 'errors'), map(int, counters[-1]))) if counters else None
    slow_commands = re.findall(r'ace6-ufs: commands after spin=(\d+)', text)
    async_slots = re.search(r'ace6-ufs: async slots=(\d+)', text)
    async_samples = re.findall(
        r'ace6-ufs: async submitted=(\d+) completed=(\d+) peak=(\d+) hw_peak=(\d+) overlap=(\d+) failures=(\d+)',
        text)
    async_queue = None
    if async_slots and async_samples:
        # Snapshot overlap can bring an older line back. These counters are
        # cumulative and completed disambiguates the final drained request.
        counters = max(tuple(map(int, sample)) for sample in async_samples)
        async_queue = dict(zip(('submitted', 'completed', 'peak', 'hw_peak', 'overlap', 'failures'), counters),
                           slots=int(async_slots[1]))
    h8_probe = re.search(r'ace6-ufs: Auto-Hibern8 read_wake=([01]) error=(-?\d+) enter=(\d+) exit=(\d+)'
                         r' runtime_ahit=([\da-f]+)', text)
    h8_exit = re.search(r'ace6-ufs: Auto-Hibern8 exit active=([01]) ahit=([\da-f]+) enter=(\d+) exit=(\d+)', text)
    hibern8 = None
    if h8_probe or h8_exit:
        hibern8 = dict(
            probe=dict(read_wake=h8_probe[1] == '1', error=int(h8_probe[2]), entries=int(h8_probe[3]),
                       exits=int(h8_probe[4]), ahit=int(h8_probe[5], 16)) if h8_probe else None,
            handback=dict(active=h8_exit[1] == '1', ahit=int(h8_exit[2], 16), entries=int(h8_exit[3]),
                          exits=int(h8_exit[4])) if h8_exit else None)
    verified = bool(capacity and gpt and capacity[1] == gpt[1])
    partitions = {}
    completed = re.search(r'ace6-ufs: partition read test completed=([01])', text)
    if verified:
        for name, start, blocks, valid in re.findall(
                r'ace6-ufs: partition (darwin(?:_var|_nvram)?) start=(\d+) blocks=(\d+) type_ok=([01])', text):
            partitions[name] = dict(start=int(start), blocks=int(blocks), type_ok=valid == '1')
        for name, count, first, last in re.findall(
                r'ace6-ufs: sample (\w+) blocks=(\d+) first=([\da-fA-F]{8}) last=([\da-fA-F]{8})', text):
            if name in partitions:
                partitions[name].update(sample_blocks=int(count), first=first.lower(), last=last.lower())
    complete = (len(partitions) == 3 and all(p['type_ok'] and p.get('sample_blocks') == 32
                                              for p in partitions.values()))
    return dict(lines=lines, capacity_bytes=int(capacity[1])*4096 if capacity else None,
                gpt_verified=verified, used_entries=int(gpt[3]) if verified else None,
                darwin_bytes=int(gpt[5])*4096 if verified else None,
                partitions=partitions, read_test_complete=(completed[1] == '1' and complete) if completed else None,
                restored=restore[1] == '1' if restore else None,
                node_registered=bool(node), system_bytes=int(node[1])*4096 if node else None,
                header_crc32=header[1].lower() if header else None, last_io=last_io, data=data_report(text),
                auto_hibern8=hibern8, async_queue=async_queue,
                commands_after_spin=int(slow_commands[-1]) if slow_commands else None,
                image_id=image[1].strip() if image else None,
                boot_mount=mount[1] if mount else None,
                root_switched=int(switched[2]) == 0 if switched else bool(init_root) or None,
                dyld_cache_read='[ ok ] read the native arm64e dyld cache after switching root' in text,
                root_switch_errno=int(switched[2]) if switched else None)


def qualification_report(text):
    zone = re.search(r'ace6-perf: zone_va=(\d+) phys_cap=(\d+) sane_size=(\d+)', text)
    vnodes = re.search(r'ace6-perf: early vnode target=(\d+)', text)
    idle = re.findall(r'ace6-psci: C4=(\d+) elapsed_ms=(\d+) CL5=(\d+) denied=(\d+) errors=(\d+) '
                      r'final=([01]) restore=(-?\d+)', text)
    features = re.search(r'psci: method=\S+ version=\S+ cpu_suspend=0x\w+ \(osi=([01]) ext_stateid=([01])\) '
                         r'psci_idle=([01]) psci_cl5=([01])', text)
    begin = re.search(r'ace6-qual: begin vnode=(\d+) pool_size=(\d+)', text)
    io = re.search(r'ace6-qual: I/O System_bytes=(\d+) System_failures=(\d+) Data_errno=(\d+) elapsed_ms=(\d+)', text)
    memory = dict.fromkeys(re.findall(
        r'ace6-qual: VM (\w+) avail_mib=(\d+) pool_mib=(\d+) compressed=(\d+) stored=(\d+) comp=(\d+) decomp=(\d+)',
        text))
    children = re.search(r'ace6-qual: VM children=(\d+)/(\d+) mib=(\d+)', text)
    done = re.search(r'ace6-qual: done io=([01]) vm=([01])', text)
    if not any((zone, vnodes, idle, begin, io, children, done)):
        return None
    idle_final = [sample for sample in idle if sample[5] == '1']
    idle_record = max(idle_final or idle, key=lambda sample: int(sample[0]), default=None)
    return dict(
        zone=dict(zip(('va_bytes', 'physical_cap', 'physical_bytes'), map(int, zone.groups()))) if zone else None,
        early_vnodes=int(vnodes[1]) if vnodes else None,
        psci_supported=dict(zip(('osi', 'extended_state', 'idle', 'cl5'),
                                (value == '1' for value in features.groups()))) if features else None,
        psci=dict(zip(('c4', 'c4_call_ms', 'cl5', 'cl5_denied', 'errors', 'final', 'restore'),
                      map(int, idle_record))) if idle_record else None,
        effective_vnodes=int(begin[1]) if begin and begin[1] != '0' else None,
        compressor_pool_bytes=int(begin[2]) if begin and begin[2] != '0' else None,
        io=dict(zip(('system_bytes', 'system_failures', 'data_errno', 'elapsed_ms'), map(int, io.groups()))) if io else None,
        io_passed=done[1] == '1' if done else None,
        memory=[dict(phase=phase, avail_mib=int(available), pool_mib=int(pool), compressor_pages=int(pages),
                     stored_pages=int(stored), compressions=int(compress), decompressions=int(decompress))
                for phase, available, pool, pages, stored, compress, decompress in memory],
        memory_children=dict(zip(('passed', 'requested', 'allocated_mib'), map(int, children.groups()))) if children else None,
        memory_passed=done[2] == '1' if done else None)


def cpu_domain_samples(text):
    # USB snapshots may repeat a timestamp after a gap. Keep the firmware level
    # separate from both the requested level and the current thermal ceiling.
    domains = {}
    pattern = (r'direct: cpu ([01]) at (\d+) busy (\d+) request (\d+) read (\d+) limit (\d+) '
               r'ceiling (\d+) temp (-?\d+) boosts (\d+) battery (-?\d+) refused ([01])(?: cl5 ([01]))?')
    for values in re.findall(pattern, text):
        domain, stamp, busy, request, read, limit, ceiling, temp, flags, battery, refused = map(int, values[:-1])
        domains[stamp, domain] = dict(time_us=stamp, domain=domain, tick_busy_permille=busy,
                                      request_khz=request, read_khz=read or None, limit_khz=limit,
                                      ceiling_khz=ceiling, cluster_c=None if temp == -10000 else temp / 10,
                                      boosts=flags, battery_c=battery if battery > -100 else None, refused=refused,
                                      cl5_in_flight=values[-1] == '1')
    return domains


def joint_windows(text, frames, submissions, sensors):
    pattern = (r'ace6-ufs: perf at (\d+) rd=(\d+) rb=(\d+) wr=(\d+) wb=(\d+) sync=(\d+) '
               r'cmd_us=(\d+) waits=(\d+) wait_us=(\d+)\b')
    snapshots = {int(stamp): tuple(map(int, counters)) for stamp, *counters in re.findall(pattern, text)}
    samples = sorted(snapshots.items())
    if len(samples) < 2:
        return []
    cpus = sorted(cpu_domain_samples(text).items())
    windows = []
    for (begin, earlier), (end, later) in zip(samples, samples[1:]):
        deltas = [b - a for a, b in zip(earlier, later)]
        if min(deltas) < 0:
            continue  # A reset or a truncated counter must not become a transfer rate.
        reads, read_bytes, writes, write_bytes, flushes, commands_us, waits, wait_us = deltas
        duration = end - begin
        result = dict(begin_us=begin, end_us=end,
                      ufs_read_bytes=read_bytes, ufs_write_bytes=write_bytes,
                      ufs_read_mib_s=round(read_bytes * 1e6 / duration / (1 << 20), 2),
                      ufs_write_mib_s=round(write_bytes * 1e6 / duration / (1 << 20), 2),
                      ufs_reads=reads, ufs_writes=writes, ufs_flushes=flushes,
                      ufs_command_us=commands_us, ufs_waits=waits, ufs_wait_us=wait_us)
        cpu = {domain: sample for (stamp, domain), sample in cpus if begin < stamp <= end}
        for domain in (0, 1):
            result[f'cpu{domain}_busy_permille'] = cpu.get(domain, {}).get('tick_busy_permille')
            result[f'cpu{domain}_read_khz'] = cpu.get(domain, {}).get('read_khz')
        gpus = [s for s in sensors if begin < s['time_us'] <= end]
        result['gpu_mhz'] = gpus[-1]['gpu_mhz'] if gpus else None
        result['gpu_observed_submissions'] = sum(begin < event['time_us'] <= end for event in submissions)
        intervals = [f['latch_interval_us'] for f in frames if f['latch_interval_us'] is not None and
                     begin <= f['latch_observed_us'] - f['latch_interval_us'] and f['latch_observed_us'] <= end]
        result['latch_intervals'] = len(intervals)
        result['latch_p95_ms'] = round(K90['q'](intervals, .95) / 1000, 3) if intervals else None
        windows.append(result)
    return windows


def validate_scenario_plan(plan):
    if not isinstance(plan, dict) or plan.get('schema_version') != 1 or not isinstance(plan.get('scenes'), list):
        raise ValueError('invalid scenario-plan.json schema')
    cursor = plan.get('initial_setup_gestures', 0)
    if not isinstance(cursor, int) or cursor < 0:
        raise ValueError('initial_setup_gestures must be non-negative')
    tolerance = plan.get('start_tolerance', 0.08)
    if not isinstance(tolerance, (int, float)) or not 0 < tolerance <= 0.25:
        raise ValueError('start_tolerance must be between zero and 0.25')

    def validate_starts(starts):
        return (isinstance(starts, list) and
                all(isinstance(point, list) and len(point) == 2 and
                    all(isinstance(value, (int, float)) and 0 <= value <= 1 for value in point)
                    for point in starts))

    has_start_regions = ('initial_setup_starts' in plan or
                         any(isinstance(spec, dict) and ('starts' in spec or 'setup_starts' in spec)
                             for spec in plan['scenes']))
    if has_start_regions:
        initial_starts = plan.get('initial_setup_starts')
        if not validate_starts(initial_starts) or len(initial_starts) != cursor:
            raise ValueError('initial_setup_starts must describe every initial setup gesture')
    names = set()
    for spec in plan['scenes']:
        if not isinstance(spec, dict):
            raise ValueError('scenario entries must be objects')
        name = spec.get('name')
        labels = spec.get('labels')
        setup = spec.get('setup_gestures', 0)
        if (not isinstance(name, str) or not name or name in names or
                not isinstance(labels, list) or not labels or
                any(not isinstance(label, str) or not label for label in labels) or
                not isinstance(setup, int) or setup < 0):
            raise ValueError('each scenario needs a unique name, labels, and non-negative setup_gestures')
        if has_start_regions:
            starts = spec.get('starts')
            setup_starts = spec.get('setup_starts')
            if (not validate_starts(starts) or len(starts) != len(labels) or
                    not validate_starts(setup_starts) or len(setup_starts) != setup):
                raise ValueError('each scenario needs start coordinates for its actions and setup gestures')
        names.add(name)
    if not names:
        raise ValueError('scenario plan must contain at least one scene')
    return plan


def touch_start_points(text, scripted=False):
    starts = {}
    pattern = r'tl: scripted touch (\d+) (\d+) (\d+) at (\d+)' if scripted else r'tl: p 1 (\d+) (\d+) (\d+) at (\d+)'
    for index, x, y, stamp in re.findall(pattern, text):
        key = (int(stamp), int(y))
        starts.setdefault(key, set()).add((int(index) if scripted else None, int(x)))
    points = []
    for (stamp, y), records in sorted(starts.items()):
        index, x = next(iter(records)) if len(records) == 1 else (None, None)
        point = dict(time_us=stamp, x=x, y=y)
        if scripted:
            point['line'] = index
        points.append(point)
    return points


def scenario_script_lines(script, plan):
    expected = list(plan.get('initial_setup_starts', []))
    for scene in plan['scenes']:
        if 'starts' not in scene:
            raise ValueError('scripted scenes require start coordinates')
        expected.extend(scene['setup_starts'])
        expected.extend(scene['starts'])
    action_lines = []
    starts = []
    for index, line in enumerate(script.splitlines(), 1):
        fields = line.split()
        if not fields or fields[0].startswith('#') or fields[0] in ('wait', 'say'):
            continue
        if fields[0] != 'swipe' or len(fields) != 6:
            raise ValueError(f'expected a scripted swipe on line {index}')
        starts.append([float(value) / 100 for value in fields[1:3]])
        action_lines.append(index)
    if starts != expected:
        raise ValueError('tap script swipe order or starting coordinates differ from the scenario plan')
    return action_lines


def touch_matches(point, expected, tolerance):
    return point['x'] is not None and all(
        abs(value / 65535 - target) <= tolerance for value, target in zip((point['x'], point['y']), expected))


def scripted_scenario_windows(plan, gestures, points, script_lines):
    expected_lines = set(script_lines)
    by_line = {}
    last_line = 0
    for window, point in zip(gestures, points, strict=True):
        line = point['line']
        if line not in expected_lines or line <= last_line or point['time_us'] != window[0]:
            break  # A script replay or inconsistent event ends this timeline.
        by_line[line] = (window, point)
        last_line = line

    lines = iter(script_lines)
    tolerance = plan.get('start_tolerance', 0.08)

    def consume(starts):
        windows = []
        for start in starts:
            event = by_line.get(next(lines))
            windows.append(event[0] if event and touch_matches(event[1], start, tolerance) else None)
        return windows

    initial_setup = consume(plan['initial_setup_starts'])
    scenes = []
    for spec in plan['scenes']:
        setup = consume(spec['setup_starts'])
        actions = consume(spec['starts'])
        selected = [(label, window) for label, window in zip(spec['labels'], actions) if window is not None]
        error = None
        if None in initial_setup or None in setup:
            error = 'setup-input-unverified'
        elif None in actions:
            error = 'measurement-input-unverified'
        scenes.append(dict(name=spec['name'], labels=[label for label, _ in selected],
                           gestures=[window for _, window in selected], expected_gestures=len(actions),
                           observed_gestures=len(selected), alignment_error=error))
    failure = next((scene['alignment_error'] for scene in scenes if scene['alignment_error']), None)
    if failure is None and len(by_line) < len(points):
        failure = 'unexpected-script-input'
    return dict(plan, alignment_status='failed' if failure else 'verified', alignment_error=failure), scenes


def scenario_windows(folder, gestures, touch_points=None, script_lines=None):
    path = folder / 'scenario-plan.json'
    if not path.is_file():
        return None, []
    plan = validate_scenario_plan(json.loads(path.read_text(encoding='utf8')))
    if script_lines is not None:
        return scripted_scenario_windows(plan, gestures, touch_points, script_lines)
    has_start_regions = 'initial_setup_starts' in plan
    if has_start_regions:
        points = touch_points or []
        cursor = 0
        failed_reason = None
        tolerance = plan.get('start_tolerance', 0.08)

        def consume(expected):
            nonlocal cursor
            if cursor >= len(gestures) or cursor >= len(points):
                return None, 'missing-input-event'
            window = gestures[cursor]
            point = points[cursor]
            cursor += 1
            if point['time_us'] != window[0] or point['x'] is None:
                return None, 'touch-coordinate-unavailable'
            if not touch_matches(point, expected, tolerance):
                return None, 'touch-start-mismatch'
            return window, None

        for expected in plan['initial_setup_starts']:
            _, failed_reason = consume(expected)
            if failed_reason:
                break

        scenes = []
        for spec in plan['scenes']:
            selected = []
            scene_error = 'not-attributed-after-sequence-error' if failed_reason else None
            if not failed_reason:
                for expected in spec['setup_starts']:
                    _, scene_error = consume(expected)
                    if scene_error:
                        break
            if scene_error is None:
                for expected in spec['starts']:
                    window, scene_error = consume(expected)
                    if scene_error:
                        break
                    selected.append(window)
            scenes.append(dict(name=spec['name'], labels=spec['labels'], gestures=selected,
                               expected_gestures=len(spec['labels']), observed_gestures=len(selected),
                               alignment_error=scene_error))
            if scene_error and failed_reason is None:
                failed_reason = scene_error
        plan = dict(plan, alignment_status='failed' if failed_reason else 'verified',
                    alignment_error=failed_reason)
        return plan, scenes

    cursor = plan.get('initial_setup_gestures', 0)
    scenes = []
    for spec in plan['scenes']:
        cursor += spec.get('setup_gestures', 0)
        labels = spec['labels']
        selected = gestures[cursor:cursor + len(labels)]
        cursor += len(labels)
        scenes.append(dict(name=spec['name'], labels=labels, gestures=selected,
                           expected_gestures=len(labels), observed_gestures=len(selected),
                           alignment_error=None))
    return plan, scenes


def summarize_ufs_window(joint, begin, end):
    rows = [row for row in joint if begin <= row['begin_us'] and row['end_us'] <= end]
    if not rows:
        return None
    covered_us = sum(row['end_us'] - row['begin_us'] for row in rows)
    read_bytes = sum(row['ufs_read_bytes'] for row in rows)
    write_bytes = sum(row['ufs_write_bytes'] for row in rows)
    return dict(sampled_windows=len(rows), covered_ms=round(covered_us / 1000, 3),
                read_mib_s=round(read_bytes * 1e6 / covered_us / (1 << 20), 2),
                write_mib_s=round(write_bytes * 1e6 / covered_us / (1 << 20), 2),
                reads=sum(row['ufs_reads'] for row in rows), writes=sum(row['ufs_writes'] for row in rows),
                flushes=sum(row['ufs_flushes'] for row in rows), waits=sum(row['ufs_waits'] for row in rows),
                wait_ms=round(sum(row['ufs_wait_us'] for row in rows) / 1000, 3))


def contact_kind(points):
    # PLQ110 reports 0..65535 on both axes. Use physical pixels for direction.
    _, x0, y0 = points[0]
    dx = max(abs(x - x0) for _, x, y in points) * 1272 / 65535
    dy = max(abs(y - y0) for _, x, y in points) * 2800 / 65535
    if max(dx, dy) < 40:
        return 'short-travel'
    if dx > dy:
        return 'horizontal'
    if y0 < 65535 * .05 and points[-1][2] > y0:
        return 'top-down'
    if y0 > 65535 * .95 and points[-1][2] < y0:
        return 'bottom-up'
    return 'vertical'


def mixed_motion(text, frames, folder=None):
    """Group observed panel intervals by movement without inferring a foreground app."""
    contacts = K90_HITCH['touch_contacts'](text)
    if not contacts:
        return None
    kinds = [contact_kind(points) for _, _, points in contacts]
    moves = [[pt[0] for pt in points[1:]] for _, _, points in contacts]
    begins = {int(n): int(at) for n, at in re.findall(r'tl: b (\d+) \d+ \d+ backboardd at (\d+)', text)}
    ready = {row['swap']: row['ready_us'] for row in frames}
    grouped, dominant, by_motion, after_ready = {}, Counter(), {}, {}
    long_frames = []
    active = []
    following = 0
    for row in sorted((r for r in frames if r['latch_interval_us']), key=lambda r: r['latch_observed_us']):
        end, elapsed, beats = row['latch_observed_us'], row['latch_interval_us'], row['latch_panel_ticks']
        start = end - elapsed
        while following < len(contacts) and contacts[following][0] < end:
            active.append(following)
            following += 1
        active = [i for i in active if contacts[i][1] > start]
        covering = [i for i in active if contacts[i][0] <= start and contacts[i][1] >= end]
        if not any(bisect_right(moves[i], start) < bisect_right(moves[i], end) for i in covering):
            continue
        # A second finger may enter or leave during a long latch interval.
        kind = 'multi' if len(active) > 1 else kinds[covering[0]]
        grouped.setdefault(kind, []).append(row)
        if beats < 3 or abs(beats * 1e6 / 120 - elapsed) > 1e6 / 120 + elapsed * .01:
            continue
        times = [begins.get(row['swap']), row['submit_us'], row['ready_us'], row['copy_begin_us'], row['copy_end_us'], end]
        if None in times or times != sorted(times):
            continue
        times = [start] + [max(start, t) for t in times]
        stages = ('before_begin', 'begin_to_submit', 'submit_to_ready', 'ready_to_copy', 'copy', 'copy_to_latch')
        costs = dict(zip(stages, (b - a for a, b in zip(times, times[1:]))))
        longest = max(costs, key=costs.get)
        long_frames.append(dict(swap=row['swap'], motion=kind, start_us=start, end_us=end, beats=beats,
                                mode=row.get('source_mode'), longest=longest,
                                **{stage + '_us': cost for stage, cost in costs.items()}))
        dominant[longest] += 1
        by_motion.setdefault(kind, Counter())[longest] += 1
        # show() can first observe the prior CTL_FLUSH after waiting for
        # the following frame's fences. Keep this delay visible in reports.
        following_ready = ready.get(row['swap'] + 1)
        if longest == 'copy_to_latch' and following_ready is not None and times[-2] <= following_ready <= end:
            after_ready.setdefault(kind, []).append(end - following_ready)
    if folder and long_frames:
        write_csv(folder/'motion-long-frames.csv', list(long_frames[0]), long_frames)
    producer = PLATFORM_REPORTS['motion_scheduler_counters'](folder, text, long_frames, describe, write_csv) if folder else None
    movement = {kind: dict(latch_pacing(rows), longest_stage_for_three_or_more_beats=by_motion.get(kind, {}),
                           copy_to_latch_after_next_ready=describe(after_ready.get(kind)))
                for kind, rows in grouped.items()}
    return dict(contacts=Counter(kinds), movement=movement,
                longest_stage_for_three_or_more_beats=dominant, producer_scheduling=producer)


def long_latch_stages(samples, frames):
    # Use the preceding observed latch, as in K90's hitch timeline. The
    # ready marker includes queue and fence wait. It is not GPU execution time.
    previous = {row['swap']: row for row in frames}
    gaps = [row for row in samples if row['latch_interval_us'] >= 25000]
    measured = []
    for row in gaps:
        before = previous.get(row['swap'] - 1)
        if not before or before['latch_observed_us'] is None or row.get('submit_us') is None:
            continue
        latch_start = row['latch_observed_us'] - row['latch_interval_us']
        times = (row['submit_us'], row['ready_us'], row['copy_begin_us'], row['copy_end_us'])
        if before['latch_observed_us'] != latch_start or any(value is None for value in times):
            continue
        if not times[0] <= times[1] <= times[2] <= times[3] <= row['latch_observed_us']:
            continue
        points = (latch_start, *(max(latch_start, time) for time in times), row['latch_observed_us'])
        measured.append([end - start for start, end in zip(points, points[1:])])
    labels = ('before_submit', 'submit_to_ready', 'ready_to_copy', 'copy', 'copy_to_latch')
    return dict(at_least_25ms=len(gaps), paired=len(measured),
                stage_ms={label: describe([row[i] for row in measured]) for i, label in enumerate(labels)})


def summarize_scenario(scene, frames, joint, submissions, sensors, cpus, metal, changes=()):
    selected = scene['gestures']
    if not selected:
        return dict(name=scene['name'], status='misaligned-input' if scene.get('alignment_error')
                    else 'insufficient-gestures', alignment_error=scene.get('alignment_error'),
                    expected_gestures=scene['expected_gestures'], observed_gestures=0,
                    display=None, cpu=[], gpu=None, ufs=None, actions=[], action_groups=[])

    begin = selected[0][0]
    end = selected[-1][1]
    action_rows = []
    active_latches, active_copies, active_samples, by_label = [], [], [], {}
    for label, (gesture_begin, gesture_end) in zip(scene['labels'], selected):
        observed = [row for row in frames if row['latch_observed_us'] is not None and
                    gesture_begin <= row['latch_observed_us'] <= gesture_end]
        first = min((row['latch_observed_us'] - gesture_begin for row in observed), default=None)
        samples = [row for row in observed if row['latch_interval_us'] is not None and
                   gesture_begin <= row['latch_observed_us'] - row['latch_interval_us']]
        latch = [row['latch_interval_us'] for row in samples]
        copies = [row['copy_interval_us'] for row in frames
                  if row['copy_interval_us'] is not None and
                  gesture_begin <= row['copy_begin_us'] - row['copy_interval_us'] and
                  row['copy_begin_us'] <= gesture_end]
        active_latches.extend(latch)
        active_samples.extend(samples)
        active_copies.extend(copies)
        group = by_label.setdefault(label, dict(gestures=0, latches=[], first_latches=[], samples=[]))
        group['gestures'] += 1
        group['latches'].extend(latch)
        group['samples'].extend(samples)
        if first is not None:
            group['first_latches'].append(first)
        action_rows.append(dict(label=label, begin_us=gesture_begin, end_us=gesture_end,
                                first_observed_latch_ms=round(first / 1000, 3) if first is not None else None,
                                latch_observation=rates(latch), latch_pacing=latch_pacing(samples),
                                software_copy=rates(copies),
                                observed_cpu_touch_boost_changes=sum(row['touch'] for row in changes
                                    if gesture_begin <= row['time_us'] <= gesture_end),
                                ufs=summarize_ufs_window(joint, gesture_begin, gesture_end)))
    action_groups = [dict(label=label, gestures=group['gestures'], latch_observation=rates(group['latches']),
                          latch_pacing=latch_pacing(group['samples']),
                          first_observed_latch=describe(group['first_latches'])) for label, group in by_label.items()]
    ufs = summarize_ufs_window(joint, begin, end)

    cpu_rows = [row for row in cpus.values() if begin <= row['time_us'] <= end]
    cpu = []
    for domain in (0, 1):
        rows = [row for row in cpu_rows if row['domain'] == domain]
        levels = [row['read_khz'] for row in rows if row['read_khz'] is not None]
        temps = [row['cluster_c'] for row in rows if row['cluster_c'] is not None]
        cpu.append(dict(domain=domain, samples=len(rows), valid_frequency_samples=len(levels),
                        mean_read_khz=round(sum(levels) / len(levels)) if levels else None,
                        peak_read_khz=max(levels, default=None), peak_c=max(temps, default=None),
                        touch_boost_samples=sum(bool(row.get('boosts', 0) & 1) for row in rows),
                        limited_samples=sum(row['limit_khz'] < row['ceiling_khz'] for row in rows),
                        refused_samples=sum(row['refused'] for row in rows)))

    gpu_rows = [row for row in sensors if begin <= row['time_us'] <= end]
    gpu_mhz = [row['gpu_mhz'] for row in gpu_rows]
    submitters = {}
    for row in submissions:
        if begin <= row['time_us'] <= end:
            process = row.get('process', 'unknown')
            submitters[process] = submitters.get(process, 0) + 1
    metal_rows = [row for row in metal if begin <= row['time_us'] <= end]
    gpu = dict(sensor_samples=len(gpu_rows), mean_mhz=round(sum(gpu_mhz) / len(gpu_mhz), 2)
               if gpu_mhz else None, peak_mhz=max(gpu_mhz, default=None),
               observed_submissions=sum(submitters.values()), observed_submissions_by_process=submitters,
               metal_windows=len(metal_rows),
               metal_errors=sum(row['errors'] for row in metal_rows))

    expected = scene['expected_gestures']
    status = ('misaligned-input' if scene.get('alignment_error') else
              'complete' if scene['observed_gestures'] == expected else 'insufficient-gestures')
    copied = [row for row in frames if begin <= row['copy_begin_us'] <= row['copy_end_us'] <= end]
    return dict(name=scene['name'], status=status, alignment_error=scene.get('alignment_error'),
                expected_gestures=expected,
                observed_gestures=scene['observed_gestures'], begin_us=begin, end_us=end,
                display=dict(latch_observation=rates(active_latches), latch_pacing=latch_pacing(active_samples),
                             long_latch_stages=long_latch_stages(active_samples, frames),
                             software_copy=rates(active_copies),
                             copy_cost=describe([row['copy_cost_us'] for row in copied]),
                             source_timing={phase: describe([row[phase] for row in copied if row.get(phase) is not None])
                                            for phase in ('before_source_us', 'source_us', 'after_source_us')}),
                cpu=cpu, gpu=gpu, ufs=ufs, actions=action_rows, action_groups=action_groups)


def scene_pipeline(text, scenes):
    """Split submit-to-ready where the preceding presenter finished its copy."""
    pairs = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        submits, shown, _, latches = K90['parse'](segment)
        for n, (ready, begin, end) in shown.items():
            if n - 1 not in shown or n not in submits or n - 1 not in submits or n - 1 not in latches:
                continue
            previous, current = submits[n - 1], submits[n]
            finished = shown[n - 1][2]
            if not (0 < current - previous < 50000 and previous <= finished <= ready <= begin <= end
                    and current <= ready and finished <= latches[n - 1][0] <= end):
                continue
            overlap = max(0, finished - current)
            pairs[n] = (previous, end, ready - current, overlap, ready - current - overlap, end - begin)
    for scene in scenes:
        if scene['status'] != 'complete':
            continue
        selected = [row for row in pairs.values() if any(
            action['begin_us'] <= row[0] and row[1] <= action['end_us'] for action in scene['actions'])]
        names = ('submit_to_ready', 'prior_frame_overlap', 'remaining_to_ready', 'presentation')
        scene['display']['pipeline'] = {name: describe([row[i] for row in selected])
                                        for i, name in enumerate(names, start=2)}


def gpu_vote_report(text):
    pattern = r'tl: gx (\d+) to (\d+) start (\d+) ack (\d+) early ([01]) touch ([01]) age (\d+)\b'
    hwsched = r'tl: gx (\d+) to (\d+) start (\d+) ack (\d+) hwsched=1 seq=\d+\b'
    events, first_touch = set(), {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        votes = {tuple(map(int, values)) for values in re.findall(pattern, segment)}
        events.update(votes)
        if not votes:
            continue
        # Require an observed preceding contact in this segment. A second
        # finger or a motion event within the 300 ms hold is not a new burst.
        contacts = sorted({(int(at), int(kind)) for kind, at in re.findall(
            r'tl: p ([123]) \d+ \d+ \d+ at (\d+)', segment)})
        starts = [at for (prev, _), (at, kind) in zip(contacts, contacts[1:])
                  if kind == 1 and at - prev >= 300000]
        for old, new, start, ack, _, touch, age in sorted(votes, key=lambda v: v[2]):
            i = bisect_right(starts, start) - 1
            if touch and new > old and ack >= start and i >= 0 and start - starts[i] < 300000:
                first_touch.setdefault(starts[i], start - starts[i])
    votes, early_touch, touch_age = [], [], []
    for old, new, start, ack, early, touch, age in events:
        if ack < start or new == old:
            continue
        votes.append(ack - start)
        if early and touch and new > old:
            early_touch.append(ack - start)
            touch_age.append(age)
    runtime_votes = {tuple(map(int, fields)) for fields in re.findall(hwsched, text)}
    votes.extend(ack - start for old, new, start, ack in runtime_votes if ack >= start and new > old)
    return dict(vote_to_ack=describe(votes), early_touch_vote_to_ack=describe(early_touch),
                last_touch_age_at_vote=describe(touch_age),
                first_touch_to_upvote=describe(list(first_touch.values())))


def cpu_change_events(text):
    changes = {}
    for values in re.findall(r'tl: cf ([01]) (\d+) (\d+) at (\d+) t([01]) w([01]) o([01])', text):
        domain, level, mhz, stamp, touch, work, overrun = map(int, values)
        changes[stamp, domain] = dict(time_us=stamp, domain=domain, level=level, request_mhz=mhz,
                                      touch=touch, work_interval=work, overrun=overrun)
    return changes


def cpu_report(folder, text):
    domains, cores, changes = cpu_domain_samples(text), {}, cpu_change_events(text)
    # CPU_ON and an allocated recount record both precede scheduler admission.
    registration = None
    for line in re.findall(r'GenericARMPE: [^\n]+processors are running [^\n]+', text):
        states = re.search(r'\(([-usR]+)[:)]', line)
        if states:
            registration = dict(states=states[1], running=states[1].count('R'),
                                scheduler_ready='the scheduler is told' in line,
                                timed_out='given up' in line)
    for stamp, loads, mask in re.findall(r'direct: cores at (\d+) permille ((?:-?\d+ ){8})preferred (\d+)', text):
        row = dict(time_us=int(stamp), preferred_mask=int(mask))
        for cpu, load in enumerate(map(int, loads.split())):
            row[f'cpu{cpu}_pct'] = load / 10 if 0 <= load <= 1000 else None
        cores[int(stamp)] = row
    for name, records in [('samples', domains), ('cores', cores), ('changes', changes)]:
        if records:
            rows = [records[key] for key in sorted(records)]
            write_csv(folder/f'cpu-{name}.csv', list(rows[0]), rows)
    stopped = re.findall(r'cpufreq: stopped, restore verified=([01])\b', text)
    restore_lines = re.findall(r'cpufreq: restore domain [01] [^\n]+', text)
    if not (registration or domains or cores or changes or stopped or restore_lines):
        return None
    clusters = []
    for domain in (0, 1):
        samples = [r for r in domains.values() if r['domain'] == domain]
        levels = [r['read_khz'] for r in samples if r['read_khz']]
        temps = [r['cluster_c'] for r in samples if r['cluster_c'] is not None]
        clusters.append(dict(domain=domain, samples=len(samples), valid_reads=len(levels),
                             cl5_skipped=sum(r['cl5_in_flight'] for r in samples),
                             failed_reads=sum(not r['cl5_in_flight'] and not r['read_khz'] for r in samples),
                             mismatched_reads=sum(r['read_khz'] is not None and r['read_khz'] != r['request_khz']
                                                  for r in samples),
                             min_read_khz=min(levels, default=None), max_read_khz=max(levels, default=None),
                             peak_c=max(temps, default=None), refused_samples=sum(r['refused'] for r in samples),
                             limited_samples=sum(r['limit_khz'] < r['ceiling_khz'] for r in samples),
                             accepted_changes=sum(d == domain for stamp, d in changes)))
    loads = []
    for cpu in range(8):
        field = f'cpu{cpu}_pct'
        valid = [r[field] for r in cores.values() if r[field] is not None]
        loads.append(dict(cpu=cpu, samples=len(valid), peak_pct=max(valid, default=None),
                          mean_pct=round(sum(valid) / len(valid), 2) if valid else None))
    return dict(registration=registration, clusters=clusters, cores=loads, windows=len(cores),
                restore_verified=stopped[-1] == '1' if stopped else None,
                restore_lines=list(dict.fromkeys(restore_lines)),
                placement_windows=sum(bool(r['preferred_mask'] & 0xc0) for r in cores.values()),
                preference_masks=dict(Counter(hex(r['preferred_mask']) for r in cores.values())))


def memory_samples(text):
    # Common prints MiB, and the file cache is part of available memory.
    pattern = (r'memory: free (\d+), files (\d+), programs (\d+), wired (\d+) '
               r'\((\d+) surfaces (\d+), ramfs (\d+)\), compressor (\d+) '
               r'\(holding (\d+)\) MB; available (\d+), kills below (\d+) '
               r'\(the idle\) and (\d+) \(anybody\)')
    fields = ('free_mib', 'files_mib', 'programs_mib', 'wired_mib', 'surfaces', 'surfaces_mib',
              'ramfs_mib', 'compressor_mib', 'compressed_input_mib', 'available_mib',
              'idle_kill_mib', 'critical_kill_mib')
    return [dict(zip(fields, map(int, values), strict=True)) for values in re.findall(pattern, text)]


def metal_windows(text):
    # K90 annibalemetal_timing.inc clears these counters after each active window.
    # Old sysctl logs can end inside the queue fields. Require a delimiter
    # after errors and keep the unobserved durations distinct from zero.
    pattern = (r'annibalemetal\[([^\]\n]+) (\d+)\]: tl: mt at (\d+) commits (\d+) '
               r'encode (\d+)/(\d+) refresh \d+/\d+ flush \d+/\d+ '
               r'completions (\d+) completed (\d+) errors (\d+) '
               r'(?:queue \d+/\d+ fence (\d+)/(\d+) writeback \d+/\d+ total (\d+)/(\d+)(?=\s|$))?')
    fields = ('pid', 'time_us', 'commits', 'encode_sum_us', 'encode_max_us', 'completions',
              'completed', 'errors', 'fence_sum_us', 'fence_max_us', 'total_sum_us', 'total_max_us')
    windows = {}
    for process, *values in re.findall(pattern, text):
        row = dict(zip(fields, (int(v) if v else None for v in values), strict=True))
        key = process, row['pid'], row['time_us']
        if key not in windows or row['total_sum_us'] is not None:
            windows[key] = dict(process=process, **row)
    return list(windows.values())


def shader_cache_report(text):
    roots = {uid: ready == '1' for uid, ready in re.findall(r'ace6-cache: uid=(\d+) root_ready=([01])', text)}
    paths = sorted(set(re.findall(r'ace6-cache: (\S+) uid=(\d+) nir=([01]) ir3=([01])', text)))
    totals = {}
    for process, pid, hits, stores in re.findall(r'ir3 cache\[([^\n]+) (\d+)\]: (\d+) hits, (\d+) stores', text):
        previous = totals.get((process, pid), (0, 0))
        totals[process, pid] = (max(previous[0], int(hits)), max(previous[1], int(stores)))
    replay_pattern = (r'say (\d+) [^:\n]+: ace6-prewarm: (\S+) replayed=(\d+) reused=(\d+) '
                      r'pending=(\d+) refused=(\d+) corrupt=(\d+) total=(\d+) ms=(\d+)')
    replay_fields = ('replayed', 'reused', 'pending', 'refused', 'corrupt', 'total', 'ms')
    replay = [dict(pid=int(pid), process=process, **dict(zip(replay_fields, map(int, counts), strict=True)))
              for pid, process, *counts in sorted(set(re.findall(replay_pattern, text)))]
    return dict(roots_ready=roots, paths=[dict(process=process, uid=int(uid), nir=nir == '1', ir3=ir3 == '1')
                                         for process, uid, nir, ir3 in paths],
                ir3=[dict(process=process, pid=int(pid), hits=hits, stores=stores)
                     for (process, pid), (hits, stores) in sorted(totals.items())],
                pipeline_replay=replay)


def kernel_touch_phases(text, scenes, latches):
    # Slot 9 belongs to rwtouch. Keep the verified script IDs as the source of
    # scene labels and require a complete matching kernel contact for phase timing.
    touch_lines = '\n'.join(re.findall(r'tl: p [123] 9 \d+ \d+ at \d+', text))
    periods = K90_HITCH['touch_periods'](touch_lines)
    down = [start for start, _, _ in periods]
    panel = sorted((stamp, swap, counter) for swap, (stamp, counter) in latches.items())
    stamps = [stamp for stamp, _, _ in panel]
    summarize = K90_UI['_summarize_beats']
    collect = K90_UI['_collect_animation_beats']
    beat_us = 1e6 / 120

    for scene in scenes:
        scene_moving = []
        matched = 0
        for action in scene['actions']:
            begin, end = action['begin_us'], action['end_us']
            # The marker precedes the write. A wider gap could select a different
            # swipe when a down/up record was lost from a USB snapshot.
            first = bisect_left(down, begin)
            stop = bisect_right(down, min(begin + 5000, end))
            if stop - first != 1:
                continue
            start, release, moved = periods[first]
            if release > end or not moved:
                continue
            frames = panel[bisect_left(stamps, start):bisect_right(stamps, end)]
            moving = []
            for at, swap, counter in frames:
                prev = latches.get(swap - 1)
                if prev is None or not start <= prev[0] < at <= release:
                    continue
                ticks = (counter - prev[1]) & 0xffffffff
                elapsed = at - prev[0]
                if ticks and abs(ticks * beat_us - elapsed) <= beat_us + elapsed * 0.01:
                    if bisect_right(moved, at) > bisect_right(moved, prev[0]):
                        moving.append(ticks)
            panel_text = '\n'.join(f'tl: l {swap} at {at} frame {counter} source ctl_flush'
                                   for at, swap, counter in frames)
            animation = collect(panel_text, [(start, release, moved)], [], 120, PAUSE / 1000)
            scene_moving.extend(moving)
            matched += 1
            action['touch_phases'] = dict(down_us=start, release_us=release, moving=summarize(moving, beat_us),
                                          **animation.get('all', {'post_release': None, 'touch_anim': None}))
        scene['kernel_touch_phases'] = dict(matched_contacts=matched, moving=summarize(scene_moving, beat_us))


def profile_counters(folder, text):
    return PLATFORM_REPORTS['profile_counters'](folder, text, describe, write_csv)


def dpu_report(text, frames, latches):
    report = PLATFORM_REPORTS['dpu_report'](text, frames, latches, describe)
    # Early preparation moves the CTL observation past the source read.
    # An interval spanning a gap in the USB ring cannot establish this order.
    pairs = {}
    for segment in text.split('\n--- snapshot discontinuity ---\n'):
        _, shown, _, taken = K90['parse'](segment)
        spans, modes = K90_HITCH['source_spans'](segment, shown)
        for swap, (_, _, _, mode, _) in modes.items():
            if swap - 1 not in taken:
                continue
            ready, start, _ = shown[swap]
            delay = taken[swap - 1][0] - ready
            before = start + spans[swap][0] - ready
            pairs.setdefault(mode, {})[swap] = (delay, before)
    for mode, group in report['by_mode'].items():
        values = pairs.get(mode, {}).values()
        group['continuous_pairs'] = len(values)
        group['ready_to_source'] = describe([before for _, before in values])
        group['prior_latch_before_read_200us'] = describe([delay for delay, before in values if 200 <= delay <= before])
    return report


def analyze(folder):
    paths = snapshot_paths(folder)
    text, gaps = snapshots(folder, paths)
    host = (folder / 'host.txt').read_text(encoding='utf8', errors='replace')
    # A final tail can contain both repeated swaps and a disjoint fragment.
    # Only merge the live portion once and never count a gap as an interval.
    exit_source = None
    panic = None
    for filename in ('usb-exit.txt', 'ramoops-exit.txt'):
        path = folder / filename
        if not path.is_file():
            continue
        packet = path.read_bytes().decode('utf8', 'replace').replace('\r', '')
        tag, _, _ = packet.partition('\n')
        if not re.fullmatch(r'ACE6-RAMLOG [0-9]+', tag):
            continue
        # An early PID 1 panic can precede the first tagged runtime snapshot.
        # Accept only a live USB exit packet captured during this run in that case.
        if tag + '\n' not in text and not (
                filename == 'usb-exit.txt' and 'ACE6-RAMLOG ' not in text
                and 'USB exit log received at ' in host and packet.startswith(tag + '\nACE6-XNU-EXIT\n')):
            continue
        exit_source = filename
        match = re.search(r'(?:== PANIC: |panic\(cpu )[^\n]+', packet)
        panic = match[0] if match else None
        _, marker, tail = packet.partition('\n--- live tail ---\n')
        if marker and tail and tail not in text:
            cut = K90['summary'].overlap(text, tail)
            if not cut:
                gaps.append(filename)
                # The exit tail is a separate capture segment, just like a USB gap.
                text += '\n--- snapshot discontinuity ---\n'
            text += tail[cut:]
        break
    sensors = hardware_samples(text)
    if sensors:
        write_csv(folder/'hardware-samples.csv', list(sensors[0]), sensors)
    memory = memory_samples(text)
    if memory:
        write_csv(folder/'memory-samples.csv', list(memory[0]), memory)
    timings = metal_windows(text)
    if timings:
        write_csv(folder/'metal-timing.csv', list(timings[0]), timings)
    processes = {}
    for row in timings:
        totals = processes.setdefault(row['process'], Counter())
        totals['windows'] += 1
        totals['timed_windows'] += int(row['total_sum_us'] is not None)
        for name in ('commits', 'completions', 'completed', 'errors', 'total_sum_us', 'fence_sum_us'):
            if row[name] is not None:
                totals[name] += row[name]
    swaps, shown, subs, latch = K90['parse'](text)
    details = {}
    admissions = K90['summary'].swap_admissions(text, details)
    source_timing, row_timing = K90_HITCH['source_spans'](text, shown)
    # K90 emits Q at submission for nonzero fences. Reads also reference BOs.
    submissions = []
    seen = set()
    for event in re.finditer(r'tl: Q (\d+) (.+?) at (\d+): (\d+) buffers, (\d+) big, (\d+) words', text):
        fence, process, stamp, buffers, big, words = event.groups()
        key = (process, stamp, fence)
        if key in seen:
            continue
        seen.add(key)
        submissions.append(dict(process=process, time_us=int(stamp), fence=int(fence),
                                buffers=int(buffers), big_buffers=int(big), words=int(words)))
    if submissions:
        write_csv(folder/'gpu-submissions.csv', list(submissions[0]), submissions)
    first = re.search(r'milestone: first_frame at (\d+\.\d+) s \(swap (\d+)\)', text)
    rows, durations, latches, copying = [], [], [], []
    for n, (ready, start, done) in sorted(shown.items(), key=lambda item: item[1][0]):
        if not ready <= start <= done:
            continue
        prev = shown.get(n-1)
        dt = (start - prev[1]) if prev and start > prev[1] else None
        if dt:
            durations.append(dt)
        measured = panel_ticks = None
        if n in latch and n-1 in latch:
            delta = (latch[n][1] - latch[n-1][1]) & 0xffffffff
            if 0 < delta <= K90['MAX_COUNTER_SKIPS'] and latch[n][0] > latch[n-1][0]:
                measured = latch[n][0] - latch[n-1][0]
                panel_ticks = delta
                latches.append(measured)
        copying.append(done-start)
        before, source, after, layers = source_timing.get(n, (None, None, None, None))
        dirty, draw, other, mode, band = row_timing.get(n, (None,) * 5)
        queued, waited, depth = admissions.get(n, (None, None, None))
        timing = dict.fromkeys(('queue_lock_start_us', 'queue_locked_us', 'queue_occupied', 'queue_replacements',
                                'consumed_us', 'surface_check_us', 'ctl_programmed_us'))
        timing.update(details.get(n, {}))
        rows.append(dict(swap=n, submit_us=swaps.get(n), ready_us=ready, copy_begin_us=start,
                         queued_us=queued, queue_wait_us=waited, queue_depth=depth, **timing,
                         copy_end_us=done, copy_cost_us=done-start, copy_interval_us=dt,
                         before_source_us=before, source_us=source, after_source_us=after, source_layers=layers,
                         source_mode=mode, dirty_us=dirty, draw_us=draw, other_source_us=other, band_rows=band,
                         latch_observed_us=latch.get(n, (None,))[0], latch_interval_us=measured,
                         panel_counter=latch.get(n, (None, None))[1], latch_panel_ticks=panel_ticks))
    if rows:
        write_csv(folder/'frame-timing.csv', list(rows[0]), rows)
    joint = joint_windows(text, rows, submissions, sensors)
    if joint:
        write_csv(folder/'joint-windows.csv', list(joint[0]), joint)
    gesture_windows = K90['gesture_windows'](text)
    gestures = []
    for begin, end in gesture_windows:
        # Require both observations in the gesture. Exclude the preceding idle time.
        def within_window(timestamp, interval):
            return [r[interval] for r in rows if r[interval] is not None
                    and begin <= r[timestamp] - r[interval] and r[timestamp] <= end]

        gestures.append(dict(touch_down_us=begin, window_ms=(end-begin)//1000,
                             software_copy=rates(within_window('copy_begin_us', 'copy_interval_us')),
                             latch_observation=rates(within_window('latch_observed_us', 'latch_interval_us'))))
    scenario_inputs = gesture_windows
    scenario_points = touch_start_points(text)
    tap_file = folder / 'scenario-taps.txt'
    script_lines = None
    if tap_file.is_file():
        plan = validate_scenario_plan(json.loads((folder / 'scenario-plan.json').read_text(encoding='utf8')))
        script_lines = scenario_script_lines(tap_file.read_text(encoding='utf8'), plan)
        scenario_points = touch_start_points(text, scripted=True)
        scripted_events = '\n'.join(f"tl: p 1 9 0 {point['y']} at {point['time_us']}" for point in scenario_points)
        scenario_inputs = K90['gesture_windows'](scripted_events)
    scenario_plan, scenario_specs = scenario_windows(folder, scenario_inputs, scenario_points, script_lines)
    cpus, changes = cpu_domain_samples(text), cpu_change_events(text)
    scenario_metrics = [summarize_scenario(spec, rows, joint, submissions, sensors,
                                           cpus, timings, changes.values())
                        for spec in scenario_specs]
    gpu_depth = K90_HITCH['gpu_depth_report'](text, scenario_metrics, describe)
    scenario_record = None
    if scenario_plan is not None:
        scene_pipeline(text, scenario_metrics)
        planned = scenario_plan.get('initial_setup_gestures', 0) + sum(
            scene.get('setup_gestures', 0) + len(scene['labels'])
            for scene in scenario_plan['scenes'])
        input_record = folder / 'scenario-input.txt'
        input_path = input_record.read_text(encoding='utf8').strip() if input_record.is_file() else (
            'direct-hid' if script_lines is not None else 'unspecified')
        if input_path == 'kernel-touch':
            kernel_touch_phases(text, scenario_metrics, latch)
        scenario_record = dict(schema_version=1, scenes=[scene['name'] for scene in scenario_specs], input_path=input_path,
                              alignment=scenario_plan.get('alignment_status', 'not-validated'),
                              alignment_error=scenario_plan.get('alignment_error'),
                              expected_gestures=planned, observed_gestures=len(scenario_inputs),
                              unassigned_gestures=max(0, len(scenario_inputs) - planned),
                              comparison_policy='Compare matching scenes and input paths with complete input and usable metric samples.')
    windows = []
    for m in re.finditer(r'MiniIOMobileFramebuffer: (\d+) frames in (\d+) ms \(\d+ a second\), '
                         r'(\d+) us each in the driver, after (\d+) us waiting for the GPU', text):
        count, ms, driver, waiting = map(int, m.groups())
        if ms > 0:
            beat = K90['summary'].WINDOW_BEAT.match(text, m.start())
            full, replaced, lost, late = map(int, beat.groups()[2:]) if beat else (None,) * 4
            windows.append(dict(frames=count, duration_ms=ms, fps=round(count*1000/ms, 2),
                                driver_us=driver, gpu_wait_us=waiting, queue_full=full,
                                replaced=replaced, lost=lost, late=late))
    if windows:
        write_csv(folder/'frame-windows.csv', list(windows[0]), windows)
    gpu = [dict(submissions=int(n), duration_ms=int(t), kernel_us=int(k), queue_us=int(q))
           for n, t, k, q in re.findall(r'AnnibaleGPU: (\d+) submissions in (\d+) ms: (\d+) us each '
                                         r'in the kernel, (\d+) of them waiting', text)]
    if gpu:
        write_csv(folder/'gpu-windows.csv', list(gpu[0]), gpu)
    pics = folder/'xnu-frames.json'
    samples = json.loads(pics.read_text()) if pics.exists() else []
    # Sparse USB reads of the 3-slot ring: the sequence advances on each captured
    # draw, not once per download. Never divide the PPM count by the run time.
    captures = []
    for a, b in zip(samples, samples[1:]):
        dt = b['kernel_nanoseconds'] - a['kernel_nanoseconds']
        if dt > 0 and b['sequence'] > a['sequence']:
            captures.append(dict(begin_sequence=a['sequence'], end_sequence=b['sequence'],
                                 duration_ms=round(dt/1e6, 3), draws=b['sequence']-a['sequence'],
                                 draw_hz=round(1e9*(b['sequence']-a['sequence'])/dt, 2)))
    if captures:
        write_csv(folder/'draw-samples.csv', list(captures[0]), captures)
    stage_file = folder/'gpu-batch-stages.json'
    stages = json.loads(stage_file.read_text()) if stage_file.exists() else []
    usb = folder/'runtime-usb.json'
    completed = sorted({int(x) for x in re.findall(r'adreno8: (\d+): completed', text)})
    maps = re.findall(r'adreno8: 16: (\d+) page mappings verified', text)
    display_matches = re.findall(r'MiniIOMobileFramebuffer: (?:display|flip:)[^\n]+', text)
    run = re.search(r"([\d.]+) fastboot.exe ACE6RAM01 \('oem', 'run'\)", host)
    end = re.search(r'([\d.]+) Android boot completed on slot (_[ab])', host)
    summary = dict(run=folder.name, snapshots=len(paths),
                   exit_source=exit_source, kernel_panic=panic,
                   gpu_faults=sorted(set(re.findall(
                       r'adreno8: (?:GPU fault:|\d+: gpu SMMU fault |AnnibaleGPU faulted;)[^\n]*', text))),
                   last_swap=rows[-1]['swap'] if rows else None,
                   root_transfer=transfer(host), ufs=ufs_report(text), qualification=qualification_report(text),
                   joint_windows=joint,
                   hardware_samples=sensors, cpu=cpu_report(folder, text), observed_metal_by_process=processes,
                   shader_cache=shader_cache_report(text), gpu_votes=gpu_vote_report(text),
                   gpu_depth=gpu_depth,
                   dpu=dpu_report(text, rows, latch), profile_counters=profile_counters(folder, text),
                   min_available_mib=min((r['available_mib'] for r in memory), default=None),
                   last_memory=memory[-1] if memory else None,
                   idle_frequency_drops=re.findall(r'adreno8: idle GPU speed [^\n]+', text),
                   runtime_usb=json.loads(usb.read_text()) if usb.exists() else None,
                   completed_stages=completed, observed_stage_times=stages,
                   hwsched_ack='HWSCHED START acknowledged' in text,
                   gpu_ifpc_confirmed=('HWSCHED START acknowledged (ifpc=1,' in text and
                                       'GPU OOB released for IFPC inter-frame GX collapse' in text),
                   verified_mappings=int(maps[-1]) if maps else None,
                   cp_checkpoints=re.findall(r'direct: CP [^\n]+', text),
                   zap_checkpoints=re.findall(r'direct: ZAP [^\n]+', text),
                   zap_messages=re.findall(r'adreno8: zap: [^\n]+', text),
                   zap_auth_confirmed='adreno8: zap: PAS 13 authentication succeeded' in text,
                   timeline_available=bool(rows), pause_threshold_ms=PAUSE/1000,
                   first_frame=dict(kernel_s=float(first[1]), swap=int(first[2])) if first else None,
                   gestures=gestures,
                   workload_scope='named-scenes' if scenario_plan is not None else 'mixed-or-unlabeled',
                   mixed_motion=mixed_motion(text, rows, folder) if scenario_plan is None else None,
                   scenario_plan=scenario_record, scenario_metrics=scenario_metrics,
                   gpu_work_us_per_submission=[int(x) for x in re.findall(
                       r'AnnibaleGPU: the GPU worked (\d+) us on each of [1-9]\d* ', text)],
                   memory_lines=re.findall(r'memory: free [^\n]+', text),
                   thermal_lines=re.findall(r'thermal: hottest sensor [^\n]+', text),
                   missing_overlap_before=gaps, stage_last_observed=stages[-1] if stages else None,
                   seconds_run_to_android_check=round(float(end[1])-float(run[1]), 3) if run and end else None,
                   android_slot=end[2] if end else None, stop_acknowledged='XNU acknowledged oem stop' in host,
                   samples=len(samples), sample_distinct_pixels=len({s['rgb565_sha256'] for s in samples}),
                   swap_events=len(rows), missing_predecessors=max(0, len(rows)-1-len(durations)),
                   software_copy=rates(durations), latch_observation=rates(latches), copy_cost=describe(copying),
                   frame_windows=windows, gpu_windows=gpu, gpu_mhz=[int(x) for x in re.findall(
                       r'AnnibaleGPU: GPU at (\d+) MHz', text)],
                   gpu_service_seen='AnnibaleGPU registered with A830 BOs' in text,
                   metal_registrations=sorted(set(re.findall(r'sbmetal26: (\S+) registration device=(\d+)', text))),
                   backboardd_tl_q_events=len(subs), display=display_matches[:12],
                   observed_submissions_by_process=dict(Counter(row['process'] for row in submissions)),
                   assertions=sorted(set(re.findall(r'(?:failed assertion |Assertion failed: )[^\n]+', text))),
                   other_crashes=sorted(set(re.findall(
                       r'hakios: crash (?!SpringBoard\[|backboardd\[)\S+\[\d+\] signal \d+', text))),
                   crashes=sorted(set(re.findall(r'hakios: crash (?:SpringBoard|backboardd)\[\d+\] signal \d+', text))))
    (folder/'performance.json').write_text(json.dumps(summary, indent=2)+'\n', encoding='utf8')
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    print(json.dumps(analyze(parser.parse_args().folder), indent=2))
