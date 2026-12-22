#!/usr/bin/env python3
"""Stage an Ace 6 resident APFS root over USB, boot once and recover to Android."""

import argparse
from bisect import bisect_right
import hashlib
import json
from pathlib import Path
import re
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib


RAM_SERIAL = 'ACE6RAM01'
XNU_USB_SERIAL = 'ACE6XNU01'
PRODUCT = 'ace6-23g90-ramboot'
CHUNK_SIZE = 512 << 20
PAGE_SIZE = 1 << 14
RAM_LIMIT = 0x138000000
RUNTIME_BUFFER_SIZE = 64 << 10
FRAME_HEADER = struct.Struct('<QQ6I')
FRAME_LAYER = struct.Struct('<IIQQ')
HOST_RETURN_BANNER = '--- the host asked for the end of the run: back to the loader ---'
TIMED_RETURN_BANNER = '--- loader_return_after expired ---'
TOUCH_RETURN_BANNER = '--- 5 fingers held on the screen for 1500 ms: back to the loader ---'
DESKTOP_FAILURE = (r'ACE6 DESKTOP (?:OWNER MISS|SUBMIT REJECT|DEVICE LOST)|DeviceLost|'
                   r'ace6-ufs: (?:root setup failed|Data (?:failed|identity rejected))|'
                   r'adreno8: \d+: FAILED|AnnibaleGPU service registration failed|'
                   r'sbmetal26: backboardd\[\d+\] registration device=0|'
                   r'gpu2-m2v: device lost:|OutOfMemory\(Device\)|kIOReturnNoResources|KERN_NO_SPACE|'
                   r'ACE6 DESKTOP BO stage=object-slots\b|VK_ERROR_OUT_OF_DEVICE_MEMORY|'
                   r'hakios: crash (?:SpringBoard|backboardd)\[\d+\] signal \d+')
POST_SWIPE_NS = 10_000_000_000
POST_SWIPE_IDLE_SECONDS = 15
GPU_SERVICE_EXIT = 'ACE6 RUNTIME EXIT reason='


def runtime_return_method(log):
    for banner, method in ((HOST_RETURN_BANNER, 'host request'), (TIMED_RETURN_BANNER, 'timer fallback'),
                           (TOUCH_RETURN_BANNER, 'five-finger hold')):
        if banner in log:
            return method
    return None


def runtime_capture_plan(boot_args, return_timeout, active_return_after=None):
    timer = re.search(r'(?:^|\s)loader_return_after=(\d+)(?:\s|$)', boot_args)
    timer_seconds = int(timer[1]) if timer else 120
    deadline_seconds = return_timeout or max(150, timer_seconds + 30)
    if return_timeout is None and active_return_after is not None:
        # Give the loader enough time to quiesce, publish its final log and
        # return to the original Android slot after a late host stop request.
        deadline_seconds = max(deadline_seconds, active_return_after + 90)
    capture_seconds = min(timer_seconds, deadline_seconds) if timer_seconds else deadline_seconds
    return capture_seconds, deadline_seconds


def validate_resident_arguments(manifest, runtime_frames=False):
    words = manifest.get('boot_args', '').split()
    if runtime_frames and manifest.get('graphics_backend') == 'direct-metal':
        values = [word.split('=', 1)[1] for word in words if word.startswith('ace6_direct_capture=')]
        try:
            capture_enabled = len(values) == 1 and int(values[0], 0) != 0
        except ValueError:
            capture_enabled = False
        if not capture_enabled:
            raise ValueError('Direct Metal runtime frames require an enabled ace6_direct_capture boot argument')
    if manifest.get('ufs_mode') == 'root-ro':
        # Ace6Ufs.c and DirectRamLog.inc require the explicit common-driver
        # disable. Absence does not select the Ace 6 UFS root implementation.
        for key, value in (('ufs', '0'), ('root_apfs', 'ufs_darwin')):
            values = [word.split('=', 1)[1] for word in words if word.startswith(key + '=')]
            if values != [value]:
                raise ValueError(f'UFS resident root requires exactly one {key}={value}')


def desktop_return_event(console, pattern):
    """Separate failures during rendering from clients losing a retired GPU."""
    running, exit_marker, _ = console.partition(GPU_SERVICE_EXIT)
    match = pattern.search(running)
    if match:
        return f'Desktop failure observed before return: {match[0]}'
    if exit_marker:
        return 'GPU service ended before the host requested return'
    return None


def verify_desktop_retirement(log):
    """Match the final hardware fence and worker release independently of USB."""
    def record(marker, fields):
        lines = [line for line in log.splitlines() if marker in line]
        if not lines:
            raise ValueError(f'Missing {marker} in final log')
        values = {}
        for name in fields.split():
            match = re.search(rf'\b{name}=(\d+)\b', lines[-1])
            if not match:
                raise ValueError(f'Invalid {name} in {marker}')
            values[name] = int(match[1])
        return values

    retired = record('ACE6 DESKTOP GPU RETIRE ', 'safe submits completed fence')
    if retired['safe'] != 1 or retired['submits'] != retired['completed']:
        raise ValueError(f'GPU retirement incomplete {retired}')
    drain = record('ACE6 DESKTOP GPU DRAIN ', 'opens closes submits completed fence')
    if drain['opens'] != drain['closes'] or any(drain[k] != retired[k] for k in ('submits', 'completed', 'fence')):
        raise ValueError(f'GPU drain and retirement disagree {drain} {retired}')
    worker = record('ace6-client-worker: state=', 'safe finished')
    if worker != {'safe': 1, 'finished': 1}:
        raise ValueError(f'GPU worker did not finish safely {worker}')
    if 'ACE6 DESKTOP POOL retire=' in log or re.search(r'ACE6 DESKTOP POOL reserve-mib=[1-9]', log):
        pool = record('ACE6 DESKTOP POOL retire=', 'retire live extents')
        if pool != {'retire': 0, 'live': 0, 'extents': 1}:
            raise ValueError(f'GPU pool still in use {pool}')
    return retired


def no_new_handoff(saved, baseline, observed_seconds):
    """Bound an idle capture without claiming the UI is hung or has passed."""
    if observed_seconds < POST_SWIPE_IDLE_SECONDS:
        return False
    anchor = saved[baseline]
    if anchor['source'] != 'gpu-handoff' or not anchor['layers']:
        return False
    for seq, frame in saved.items():
        if seq <= baseline:
            continue
        if frame['source'] != 'gpu-handoff' or frame['rgb565_sha256'] != anchor['rgb565_sha256']:
            return False
        if len(frame['layers']) != len(anchor['layers']):
            return False
        for layer, old in zip(frame['layers'], anchor['layers']):
            if any(layer[key] != old[key] for key in ('pid', 'surface', 'generation', 'metal_completion_token')):
                return False
    return True


def save_desktop_frames(data, output, saved):
    if len(data) < 16:
        raise ValueError('truncated XNU framebuffer snapshot')
    magic, width, height, count = struct.unpack_from('<4sIII', data)
    if (magic, width, height) != (b'AC6F', 64, 140) or not 1 <= count <= 3:
        raise ValueError('unknown XNU framebuffer snapshot format')
    pixel_offset = FRAME_HEADER.size + 4 * FRAME_LAYER.size
    frame_size = pixel_offset + width * height * 2
    if len(data) != 16 + count * frame_size:
        raise ValueError('XNU framebuffer snapshot length differs from its header')
    for offset in range(16, len(data), frame_size):
        sequence, ns, swap, drawn, fresh, flags, underruns, late = FRAME_HEADER.unpack_from(data, offset)
        if sequence in saved:
            continue
        layers = []
        for i in range(4):
            surface, pid, generation, token = FRAME_LAYER.unpack_from(
                data, offset + FRAME_HEADER.size + i * FRAME_LAYER.size
            )
            if drawn & (1 << i):
                # Direct Metal references shared IOSurfaces for reads and writes alike.
                # A BO fence is not a Metal completion token or proof of the writer.
                if flags & 4:
                    layers.append(dict(layer=i, surface=surface, pid=None, generation=None,
                                       metal_completion_token=None, source='unattributed', fresh=None,
                                       direct_surface_fence=token))
                    continue
                source = ('gpu-handoff' if token else 'cpu-write-observed') if pid and generation else 'unattributed'
                layers.append(dict(layer=i, surface=surface, pid=pid, generation=generation,
                                   metal_completion_token=token, source=source, fresh=bool(fresh & (1 << i))))
        sources = {layer['source'] for layer in layers}
        if len(sources) == 1:
            source = next(iter(sources))
        else:
            source = 'multiple-layer-sources' if sources else 'framebuffer-clear'
        raw = data[offset + pixel_offset:offset + frame_size]
        # The display can keep swapping a completed IOSurface after DeviceLost.
        # A fresh swap alone says nothing about a new Metal completion.
        pixel_hash = hashlib.sha256(raw).hexdigest()
        previous = next(reversed(saved.values()), None)
        same_pixels = previous is not None and previous['rgb565_sha256'] == pixel_hash
        previous_layers = previous['layers'] if previous else []
        for layer in layers:
            if layer['source'] == 'gpu-handoff':
                layer['repeated_gpu_handoff'] = any(
                    all(old[key] == layer[key] for key in ('surface', 'pid', 'generation', 'metal_completion_token'))
                    for old in previous_layers
                )
        rgb = bytearray()
        for (pixel,) in struct.iter_unpack('<H', raw):
            red, green, blue = pixel >> 11, (pixel >> 5) & 63, pixel & 31
            rgb.extend(((red << 3) | (red >> 2), (green << 2) | (green >> 4), (blue << 3) | (blue >> 2)))
        name = f'xnu-frame-{sequence:06d}-{source}.ppm'
        (output / name).write_bytes(f'P6\n{width} {height}\n255\n'.encode('ascii') + rgb)
        saved[sequence] = dict(sequence=sequence, kernel_nanoseconds=ns, swap=swap, image=name,
                               source=source, layers=layers, sampled_black=not any(raw),
                               rgb565_sha256=pixel_hash, same_pixels_as_previous_sample=same_pixels,
                               bottom_clear=bool(flags & 1), flip_requested=bool(flags & 2),
                               underruns_since_report=underruns, late_flushes_since_report=late)
        if flags & 4:
            saved[sequence].update(backend='direct-metal', underruns_since_report=None,
                                   late_flushes_since_report=None, late_flushes_total=late)
    (output / 'xnu-frames.json').write_text(
        json.dumps([saved[seq] for seq in sorted(saved)], indent=2) + '\n', encoding='utf-8'
    )


def post_swipe_gpu_progress(saved, baseline):
    """Require new bottom-layer completions and changing pixels across USB snapshots."""
    anchor = saved[baseline]
    first_ns = None
    previous_token = 0
    generations = {}
    pixels = set()
    pid = None
    for seq in sorted(saved):
        frame = saved[seq]
        layers = frame['layers']
        if frame['source'] != 'gpu-handoff' or not layers or layers[0]['layer'] != 0:
            if seq >= baseline:
                return False
            continue
        layer = layers[0]
        if seq == baseline:
            pid = layer['pid']
        if seq > baseline and layer['pid'] != pid:
            return False
        key = (layer['pid'], layer['surface'])
        token = layer['metal_completion_token']
        generation = layer['generation']
        advanced = token > previous_token and generation > generations.get(key, 0)
        generations[key] = max(generation, generations.get(key, 0))
        if seq < baseline:
            continue
        previous_token = max(token, previous_token)
        if seq == baseline or not advanced or frame['sampled_black'] or not layer['fresh']:
            continue
        if first_ns is None:
            first_ns = frame['kernel_nanoseconds']
        pixels.add(frame['rgb565_sha256'])
    return (first_ns is not None and first_ns > anchor['kernel_nanoseconds']
            and advanced and layer['fresh'] and not frame['sampled_black']
            and len(pixels) >= 3 and frame['kernel_nanoseconds'] - first_ns >= POST_SWIPE_NS)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--tools', type=Path, required=True)
    ap.add_argument('--serial', required=True)
    ap.add_argument('--stage1', type=Path, required=True)
    ap.add_argument('--root', type=Path, help='resident APFS root if the XNUP has a separate root')
    ap.add_argument('--payload', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    ap.add_argument('--scenario-plan', type=Path,
                    help='K90-style gesture labels used for per-scene performance reporting')
    ap.add_argument('--scenario-taps', type=Path,
                    help='touch script embedded in the payload auxiliary image for this scenario plan')
    ap.add_argument('--return-timeout', type=int,
                    help='seconds to wait for USB logs after the loader accepts the run command')
    ap.add_argument('--screenshot', action='store_true', help='retrieve the final GOP framebuffer')
    ap.add_argument('--runtime-usb', action='store_true',
                    help='verify the XNU USB2 debug service and its 64 KiB RAM round trip')
    ap.add_argument('--runtime-logs', action='store_true',
                    help='retrieve console snapshots before the kernel returns to UEFI')
    ap.add_argument('--stay-running', action='store_true',
                    help='leave XNU running after the runtime USB round trip and first console snapshot')
    ap.add_argument('--runtime-frames', action='store_true',
                    help='retrieve pixels and matching renderer metadata from the running kernel')
    ap.add_argument('--active-return-after', type=int, metavar='SECONDS',
                    help='request return after this minimum runtime and the requested captures')
    match_options = ap.add_mutually_exclusive_group()
    match_options.add_argument('--active-return-match', metavar='REGEX',
                               help='also require this regular expression in the live console tail')
    match_options.add_argument('--active-return-seen', metavar='REGEX',
                               help='poll verified console tails before the minimum runtime and remember a match')
    match_options.add_argument('--active-return-desktop', action='store_true',
                               help='stop on a desktop failure, GPU service exit, sustained frames or 15s without a new handoff after gestures')
    args = ap.parse_args()
    if args.scenario_plan:
        if not args.scenario_plan.is_file():
            ap.error(f'missing scenario plan: {args.scenario_plan}')
        if not args.scenario_taps or not args.scenario_taps.is_file():
            ap.error('--scenario-plan requires the matching --scenario-taps file')
        try:
            plan = json.loads(args.scenario_plan.read_text(encoding='utf-8'))
            analyzer = runpy.run_path(str(Path(__file__).parent / 'gpu/direct-metal/performance.py'))
            analyzer['validate_scenario_plan'](plan)
            analyzer['scenario_script_lines'](args.scenario_taps.read_text(encoding='utf-8'), plan)
        except (OSError, ValueError) as error:
            ap.error(f'invalid scenario plan: {error}')
    if args.active_return_desktop and not (args.runtime_logs and args.runtime_frames):
        ap.error('--active-return-desktop requires --runtime-logs and --runtime-frames')
    if args.active_return_desktop:
        args.active_return_seen = DESKTOP_FAILURE
    if (args.runtime_logs or args.runtime_frames or args.active_return_after is not None) and not args.runtime_usb:
        ap.error('runtime snapshots and active return require --runtime-usb')
    if args.stay_running and (not args.runtime_logs or args.active_return_after is not None or
                              args.scenario_plan or args.runtime_frames or args.screenshot):
        ap.error('--stay-running needs --runtime-logs and cannot be combined with a return or capture scenario')
    match_pattern = args.active_return_seen if args.active_return_seen is not None else args.active_return_match
    if match_pattern is not None and args.active_return_after is None:
        ap.error('a return pattern requires --active-return-after')
    try:
        active_match = re.compile(match_pattern) if match_pattern is not None else None
    except re.error as error:
        ap.error(f'invalid return pattern: {error}')
    root_size = args.root.stat().st_size if args.root else 0
    payload_size = args.payload.stat().st_size
    if args.root and (not 0 < root_size <= RAM_LIMIT or root_size % PAGE_SIZE):
        ap.error('APFS image must be aligned to 16 KiB and fit the resident RAM window')
    if not 0 < payload_size <= 64 << 20:
        ap.error('XNUP file must fit the 64 MiB staging window')
    manifest_path = args.payload.with_name(args.payload.name + '.json')
    direct = False
    manifest = {}
    if manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
        direct = manifest.get('graphics_backend') == 'direct-metal'
        expected_root_size = manifest.get('resident_root_bytes')
        if expected_root_size is not None and root_size != expected_root_size:
            ap.error(f'XNUP manifest requires a resident root of {expected_root_size} bytes, got {root_size}')
        if direct:
            if not args.root or not args.runtime_logs:
                ap.error('Direct Metal needs --root, --runtime-usb and --runtime-logs for reset-safe capture')
            with args.root.open('rb') as image:
                if hashlib.file_digest(image, 'sha256').hexdigest() != manifest.get('resident_root_sha256'):
                    ap.error('Direct Metal System image differs from the verified root')
        expected_payload_hash = manifest.get('payload_sha256')
        if expected_payload_hash:
            with args.payload.open('rb') as image:
                if hashlib.file_digest(image, 'sha256').hexdigest() != expected_payload_hash:
                    ap.error('XNUP file does not match its manifest SHA-256')
    capture_seconds, deadline_seconds = runtime_capture_plan(
        manifest.get('boot_args', ''), args.return_timeout, args.active_return_after)
    try:
        validate_resident_arguments(manifest, args.runtime_frames)
    except ValueError as error:
        ap.error(str(error))
    if args.scenario_plan:
        expected_tap_hash = manifest.get('tap_script_sha256')
        if expected_tap_hash is None:
            ap.error('payload manifest does not record a tap script hash')
        with args.scenario_taps.open('rb') as script:
            if hashlib.file_digest(script, 'sha256').hexdigest() != expected_tap_hash:
                ap.error('tap script does not match the payload manifest')
    if not args.stage1.is_file():
        ap.error('missing stage1 image')
    if args.active_return_after is not None and not 0 < args.active_return_after < capture_seconds:
        ap.error('--active-return-after must be between zero and the capture deadline')
    candidate_stage1 = args.payload.with_name('ace6-stage1-ramboot.json')
    if candidate_stage1.is_file():
        stage1_manifest = json.loads(candidate_stage1.read_text(encoding='utf-8'))
        expected_stage1_hash = stage1_manifest['image_sha256']
        with args.stage1.open('rb') as image:
            if hashlib.file_digest(image, 'sha256').hexdigest() != expected_stage1_hash:
                ap.error('stage1 image does not match ace6-stage1-ramboot.json in the payload directory')
    scratch = Path(tempfile.gettempdir())
    scratch_bytes = max(min(root_size, CHUNK_SIZE), payload_size, (64 << 20) if args.screenshot else 0)
    if shutil.disk_usage(scratch).free < scratch_bytes:
        ap.error(f'temporary directory {scratch} needs {scratch_bytes} free bytes for USB staging')
    args.output.mkdir(parents=True, exist_ok=False)
    if args.scenario_plan:
        shutil.copyfile(args.scenario_plan, args.output / 'scenario-plan.json')
        shutil.copyfile(args.scenario_taps, args.output / 'scenario-taps.txt')
        (args.output / 'scenario-input.txt').write_text(manifest.get('tap_input_path', 'direct-hid') + '\n',
                                                       encoding='utf-8')

    def host_event(message):
        with (args.output / 'host.txt').open('a', encoding='utf-8') as log:
            log.write(f'{time.monotonic():.3f} {message}\n')

    def run(tool, serial, *command, timeout=12, check=True):
        argv = [str(args.tools / tool), '-s', serial, *map(str, command)]
        try:
            result = subprocess.run(argv, capture_output=True, text=True, errors='replace', timeout=timeout)
            text = result.stdout + result.stderr
            if check and result.returncode:
                raise RuntimeError(f'{command[0]} failed: {text.strip()}')
            return text
        finally:
            with (args.output / 'host.txt').open('a', encoding='utf-8') as log:
                log.write(f'{time.monotonic():.3f} {tool} {serial} {command}\n')
                if 'result' in locals():
                    log.write(text)

    def adb(*command, **kwargs):
        return run('adb.exe', args.serial, *command, **kwargs)

    def fastboot(serial, *command, **kwargs):
        return run('fastboot.exe', serial, *command, **kwargs)

    def getvar(serial, name, timeout=4):
        text = fastboot(serial, 'getvar', name, timeout=timeout)
        match = re.search(rf'^{re.escape(name)}:\s*([^\r\n]+)', text, re.MULTILINE)
        if match is None:
            raise RuntimeError(f'no value returned for {name}')
        return match[1].strip()

    def wait_for(get_value, expected, seconds):
        expires = time.monotonic() + seconds
        while time.monotonic() < expires:
            try:
                if get_value() == expected:
                    return
            except (RuntimeError, subprocess.TimeoutExpired):
                pass
            time.sleep(1)
        raise RuntimeError(f'timed out waiting for {expected!r}')

    def android_booted():
        return adb('shell', 'getprop', 'sys.boot_completed', timeout=4).strip()

    def probe(read):
        try:
            return read()
        except (RuntimeError, subprocess.TimeoutExpired):
            return None

    def restore_android(slot):
        expires = time.monotonic() + 40
        while time.monotonic() < expires:
            if probe(android_booted) == '1':
                break
            if probe(lambda: getvar(RAM_SERIAL, 'product')) == PRODUCT:
                reboot = lambda: fastboot(RAM_SERIAL, 'oem', 'reboot', timeout=8)
            elif probe(lambda: getvar(args.serial, 'product')) == 'sun':
                reboot = lambda: fastboot(args.serial, 'reboot', timeout=8)
            else:
                time.sleep(1)
                continue
            if probe(reboot) is not None:
                break
        wait_for(android_booted, '1', 120)
        if adb('shell', 'getprop', 'ro.boot.slot_suffix').strip() != slot:
            raise RuntimeError('Android returned on a different slot')
        host_event(f'Android boot completed on slot {slot}')
        print(f'Android boot completed on slot {slot[1:]}', flush=True)

    def receive_log():
        size = int(getvar(RAM_SERIAL, 'log-bytes'), 16)
        if not 0 < size <= 2 << 20:
            raise RuntimeError(f'invalid firmware log size {size}')
        out = args.output / 'returned-log.txt'
        fastboot(RAM_SERIAL, 'oem', 'log')
        fastboot(RAM_SERIAL, 'get_staged', out)
        if out.stat().st_size != size:
            raise RuntimeError(f'USB log size mismatch: received {out.stat().st_size}, expected {size}')
        print(f'Retrieved {size} bytes of RAM boot log', flush=True)
        return out

    def receive_screenshot():
        fastboot(RAM_SERIAL, 'oem', 'screenshot')
        geometry = getvar(RAM_SERIAL, 'screen')
        match = re.fullmatch(r'(\d+) (\d+) (\d+) (bgrx|rgbx)', geometry)
        if match is None:
            raise RuntimeError(f'invalid framebuffer geometry {geometry!r}')
        width, height, stride = map(int, match.groups()[:3])
        if width <= 0 or not 0 < height <= 8192 or not width * 4 <= stride <= 65536 or stride * height > 64 << 20:
            raise RuntimeError(f'invalid framebuffer size {geometry!r}')
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            raw = Path(tmp) / 'frame.bin'
            fastboot(RAM_SERIAL, 'get_staged', raw, timeout=30)
            if raw.stat().st_size != stride * height:
                raise RuntimeError('USB framebuffer size differs from the firmware geometry')
            shot = args.output / 'returned-screen.ppm'
            red, blue = (2, 0) if match[4] == 'bgrx' else (0, 2)
            with raw.open('rb') as frame, shot.open('wb') as image:
                image.write(f'P6\n{width} {height}\n255\n'.encode('ascii'))
                row = bytearray(width * 3)
                for _ in range(height):
                    pixels = frame.read(stride)[:width * 4]
                    row[0::3], row[1::3], row[2::3] = pixels[red::4], pixels[1::4], pixels[blue::4]
                    image.write(row)
        print(f'Retrieved {width}×{height} framebuffer', flush=True)

    def check_runtime_usb():
        wait_for(lambda: getvar(XNU_USB_SERIAL, 'product'), 'ace6-xnu-usb', 45)
        sample_gpu_stage()
        state = getvar(XNU_USB_SERIAL, 'kernel-state')
        download_limit = (2 << 20) if 'ace6_usb=2' in manifest.get('boot_args', '').split() else RUNTIME_BUFFER_SIZE
        if state != 'running' or int(getvar(XNU_USB_SERIAL, 'max-download-size'), 16) != download_limit:
            raise RuntimeError('unexpected XNU USB service state or buffer limit')

        counters = ('xnu-rx-bytes', 'xnu-tx-bytes')
        before = [int(getvar(XNU_USB_SERIAL, name), 16) for name in counters]
        data = hashlib.shake_256(b'Ace 6 23G90 USB2 loopback').digest(RUNTIME_BUFFER_SIZE)
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            sent, received = Path(tmp) / 'sent.bin', Path(tmp) / 'received.bin'
            sent.write_bytes(data)
            fastboot(XNU_USB_SERIAL, 'stage', sent, timeout=12)
            if int(getvar(XNU_USB_SERIAL, 'ram-crc32'), 16) != zlib.crc32(data):
                raise RuntimeError('XNU USB upload CRC differs from the host')
            fastboot(XNU_USB_SERIAL, 'get_staged', received, timeout=12)
            if received.read_bytes() != data:
                raise RuntimeError('XNU USB round-trip bytes differ from the host')
        after = [int(getvar(XNU_USB_SERIAL, name), 16) for name in counters]
        if any(end - start != len(data) for start, end in zip(before, after)):
            raise RuntimeError('XNU USB counters differ from the round-trip size')
        (args.output / 'runtime-usb.json').write_text(json.dumps({
            'serial': XNU_USB_SERIAL, 'kernel_state': state, 'bytes_each_way': len(data),
            'sha256': hashlib.sha256(data).hexdigest(),
            'device_counters': dict(zip(counters, after)),
        }, indent=2) + '\n', encoding='utf-8')
        print('XNU USB enumerated and verified 65,536 bytes in each direction', flush=True)

    def receive_runtime_blob(command):
        fastboot(XNU_USB_SERIAL, 'oem', command, timeout=1)
        size = int(getvar(XNU_USB_SERIAL, 'ram-bytes', timeout=1), 16)
        if not 0 < size <= RUNTIME_BUFFER_SIZE:
            raise RuntimeError(f'invalid XNU snapshot size {size}')
        crc = int(getvar(XNU_USB_SERIAL, 'ram-crc32', timeout=1), 16)
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            staged = Path(tmp) / 'snapshot.bin'
            fastboot(XNU_USB_SERIAL, 'get_staged', staged, timeout=3)
            data = staged.read_bytes()
        if len(data) != size or zlib.crc32(data) != crc:
            raise RuntimeError('XNU snapshot size or CRC differs from the host')
        return data

    matched_tail = False
    matched_reason = None
    gestures_done = False
    swipe_baseline = None
    swipe_baseline_time = None

    def matches_return_condition(tail, saved_name=None):
        nonlocal matched_tail, matched_reason, gestures_done
        if active_match is None or matched_tail:
            return True
        if args.active_return_desktop and not gestures_done and b'taps: the script is done' in tail:
            gestures_done = True
            if saved_name is None:
                (args.output / 'runtime-log-gestures.txt').write_bytes(tail)
            host_event('Gesture script completed in verified XNU console tail')
        console = tail.decode('utf-8', errors='replace')
        if args.active_return_desktop:
            matched_reason = desktop_return_event(console, active_match)
            if matched_reason is None:
                return False
        elif not active_match.search(console):
            return False
        if args.active_return_seen is not None:
            if saved_name is None:
                saved_name = 'runtime-log-match.txt'
                (args.output / saved_name).write_bytes(tail)
            host_event(f'Active return pattern found in {saved_name}')
            matched_tail = True
        return True

    def receive_runtime_log(kind, name):
        for attempt in range(3):
            try:
                log = receive_runtime_blob(f'log-{kind}')
                break
            except RuntimeError as error:
                if attempt == 2 or 'console snapshot unavailable' not in str(error):
                    raise
                time.sleep(0.05)
        if ramlog and re.match(rb'ACE6-RAMLOG [0-9]+\nACE6-XNU-EXIT\n', log):
            exit_log = args.output / 'usb-exit.txt'
            if not exit_log.exists():
                exit_log.write_bytes(log)
                host_event(f'USB exit log received at {time.monotonic() - run_started:.3f}s')
            return
        (args.output / name).write_bytes(log)
        if kind == 'tail' and args.active_return_seen is not None:
            matches_return_condition(log, name)
        print(f'Retrieved {len(log)} bytes of running XNU console at '
              f'{time.monotonic() - run_started:.1f}s into {name}', flush=True)

    saved_frames = {}

    def sample_runtime_frames():
        try:
            data = receive_runtime_blob('desktop-frames')
            previous = len(saved_frames)
            save_desktop_frames(data, args.output, saved_frames)
        except (RuntimeError, subprocess.TimeoutExpired, ValueError) as error:
            if 'no desktop frame available' not in str(error):
                print(f'XNU framebuffer snapshot failed: {error}', flush=True)
            return False
        if len(saved_frames) > previous:
            print(f'Retrieved {len(saved_frames) - previous} new XNU framebuffer samples at '
                  f'{time.monotonic() - run_started:.1f}s', flush=True)
        return bool(saved_frames)

    def sample_runtime_log(kind, name):
        try:
            receive_runtime_log(kind, name)
        except (RuntimeError, subprocess.TimeoutExpired, ValueError) as error:
            print(f'XNU console snapshot {name} failed: {error}', flush=True)
            return False
        return True

    def sample_scheduled_log(elapsed):
        nonlocal next_match_check, runtime_log_saved
        # A one-off GPU completion can scroll out of the 64 KiB tail between
        # regular snapshots. Keep only the matching tail for extra probes.
        watching = (args.active_return_seen is not None and not matched_tail
                    and elapsed < args.active_return_after)
        if args.runtime_logs and runtime_log_times and elapsed >= runtime_log_times[0]:
            # A tail is a live snapshot. One read covers all due slots, even
            # when the previous transfer or screenshot overran its deadline.
            del runtime_log_times[:bisect_right(runtime_log_times, elapsed)]
            stamp = f'{time.monotonic() - run_started:07.3f}'
            runtime_log_saved |= sample_runtime_log('tail', f'runtime-log-{stamp}.txt')
        elif watching and elapsed >= next_match_check:
            try:
                matches_return_condition(receive_runtime_blob('log-tail'))
            except (RuntimeError, subprocess.TimeoutExpired, ValueError) as error:
                print(f'XNU return condition sample failed: {error}', flush=True)
        else:
            return
        next_match_check = elapsed + 5

    gpu_stages = []

    def sample_gpu_stage():
        try:
            stage = int(getvar(XNU_USB_SERIAL, 'gpu-batch-stage', timeout=0.5), 16)
        except (RuntimeError, subprocess.TimeoutExpired, ValueError):
            return False
        if not gpu_stages or gpu_stages[-1]['stage'] != stage:
            gpu_stages.append({'seconds': round(time.monotonic() - run_started, 3), 'stage': stage})
            (args.output / 'gpu-batch-stages.json').write_text(
                json.dumps(gpu_stages, indent=2) + '\n', encoding='utf-8')
            print(f'GPU batch stage {stage}', flush=True)
        return True

    def request_active_return():
        nonlocal runtime_log_saved, swipe_baseline, swipe_baseline_time
        try:
            tail = receive_runtime_blob('log-tail')
        except (RuntimeError, subprocess.TimeoutExpired, ValueError):
            return None
        matched = matches_return_condition(tail)
        if not matched and not gestures_done:
            return None
        if args.runtime_frames and not sample_runtime_frames() and not (direct and matched_reason):
            return None
        if args.active_return_desktop:
            if matched:
                host_event(matched_reason)
            elif swipe_baseline is None:
                # The first snapshot can still hold three pre-swipe frames.
                swipe_baseline = max(saved_frames)
                swipe_baseline_time = time.monotonic()
                host_event(f'Post-gesture frame baseline sequence={swipe_baseline}')
                return None
            elif direct:
                # The K90 BO fence may be a read. Collect after the gesture without
                # using the old writer-token heuristic to claim GPU progress.
                if time.monotonic() - swipe_baseline_time < POST_SWIPE_IDLE_SECONDS:
                    return None
                host_event('Direct Metal post-gesture observation ended, writer attribution unavailable')
            elif no_new_handoff(saved_frames, swipe_baseline, time.monotonic() - swipe_baseline_time):
                host_event(f'Post-gesture capture idle for {POST_SWIPE_IDLE_SECONDS}s without a new GPU handoff')
            elif not post_swipe_gpu_progress(saved_frames, swipe_baseline):
                return None
            else:
                host_event(f'Post-gesture GPU capture complete sequence={max(saved_frames)}')
        (args.output / 'runtime-log-before-stop.txt').write_bytes(tail)
        runtime_log_saved = True
        elapsed = time.monotonic() - run_started
        host_event(f'Sending XNU oem stop at {elapsed:.3f}s after run')
        try:
            fastboot(XNU_USB_SERIAL, 'oem', 'stop', timeout=3)
        except (RuntimeError, subprocess.TimeoutExpired) as error:
            host_event(f'XNU oem stop was not acknowledged: {error}')
            print(f'XNU stop was not acknowledged; waiting for UEFI or timer: {error}', flush=True)
            return False
        host_event('XNU acknowledged oem stop')
        print(f'XNU acknowledged active return at {elapsed:.1f}s; waiting for UEFI logs', flush=True)
        return True

    def stage_root(part):
        if root_size > int(getvar(RAM_SERIAL, 'root-limit'), 16):
            raise RuntimeError('firmware RAM root limit is smaller than the image')
        sent = 0
        with args.root.open('rb') as root:
            while sent < root_size:
                count = min(root_size - sent, CHUNK_SIZE)
                crc = 0
                with part.open('wb') as out:
                    for _ in range(0, count, 1 << 20):
                        block = root.read(min(1 << 20, count - out.tell()))
                        if not block:
                            raise RuntimeError('APFS source ended during staging')
                        out.write(block)
                        crc = zlib.crc32(block, crc)
                command = ('ramdisk', 'append') if sent else ('ramdisk',)
                fastboot(RAM_SERIAL, 'oem', *command)
                fastboot(RAM_SERIAL, 'stage', part, timeout=180)
                if int(getvar(RAM_SERIAL, 'ram-bytes'), 16) != count:
                    raise RuntimeError('RAM chunk length differs from the host')
                if int(getvar(RAM_SERIAL, 'ram-crc32'), 16) != crc:
                    raise RuntimeError('RAM chunk CRC differs from the host')
                sent += count
                if int(getvar(RAM_SERIAL, 'root-bytes'), 16) != sent:
                    raise RuntimeError('resident root size differs from the host')
                print(f'Staged and checked {sent}/{root_size} root bytes', flush=True)

    wait_for(android_booted, '1', 10)
    slot = adb('shell', 'getprop', 'ro.boot.slot_suffix').strip()
    if slot not in ('_a', '_b'):
        raise RuntimeError(f'unexpected Android slot {slot!r}')
    ramlog = None
    if direct and 'ace6_ramlog=1' in manifest.get('boot_args', '').split():
        ramlog = runpy.run_path(str(Path(__file__).parent / 'gpu/direct-metal/ramlog.py'))
        ramlog['check_console'](adb)

    leave_running = False
    try:
        adb('reboot', 'bootloader')
        wait_for(lambda: getvar(args.serial, 'product'), 'sun', 45)
        for name, expected in [('unlocked', 'yes'), ('is-userspace', 'no'), ('current-slot', slot[1:])]:
            if getvar(args.serial, name) != expected:
                raise RuntimeError(f'unexpected stock bootloader state for {name}')
        fastboot(args.serial, 'boot', args.stage1, timeout=45)
        wait_for(lambda: getvar(RAM_SERIAL, 'product'), PRODUCT, 45)
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            part = Path(tmp) / 'chunk.bin'
            if args.root:
                stage_root(part)
            fastboot(RAM_SERIAL, 'stage', args.payload, timeout=30)
            fastboot(RAM_SERIAL, 'get_staged', part, timeout=30)
            with part.open('rb') as remote, args.payload.open('rb') as local:
                if hashlib.file_digest(remote, 'sha256').digest() != hashlib.file_digest(local, 'sha256').digest():
                    raise RuntimeError('firmware XNUP readback differs from the host')
        fastboot(RAM_SERIAL, 'oem', 'run')
        run_started = time.monotonic()
        deadline = run_started + deadline_seconds
        print('Loader accepted the run command; waiting for USB log return', flush=True)
        runtime_error = None
        if args.runtime_usb:
            try:
                check_runtime_usb()
            except (RuntimeError, subprocess.TimeoutExpired, ValueError) as error:
                runtime_error = error
                print(f'XNU USB verification failed: {error}', flush=True)
        if args.stay_running:
            if runtime_error is not None:
                raise runtime_error
            (args.output / 'runtime-log-initial.txt').write_bytes(receive_runtime_blob('log-tail'))
            host_event('XNU left running after USB round trip and verified log snapshot')
            leave_running = True
            return
        runtime_log_times = sorted({
            *range(5, 21, 5), *range(30, capture_seconds - 19, 15),
            capture_seconds - 20, capture_seconds - 15,
            capture_seconds - 10, capture_seconds - 5,
        })
        runtime_log_times = [second for second in runtime_log_times if 0 < second < capture_seconds]
        runtime_frame_times = [30, 45, 60, 75, 85, 90, *range(94, capture_seconds - 2, 2)]
        profile_direct = direct and 'touch_lat=1' in manifest.get('boot_args', '').split()
        wifi_run = bool(manifest.get('wifi_firmware'))
        if wifi_run and args.runtime_logs:
            # SpringBoard can fill the 64 KiB console tail between the default samples.
            # Capture the firmware handshake and wifid startup without injecting gestures.
            runtime_log_times = sorted(set(runtime_log_times) | {
                tick / 2 for tick in range(12, min(80, capture_seconds * 2))
            } | set(range(40, min(115, capture_seconds))))
        if profile_direct:
            # The device exposes only the most recent 64 KiB. Keep the event
            # timelines around both gestures and deduplicate them by device time.
            # Retain both halves of the busy SpringBoard startup window.
            runtime_log_times = list(range(2, capture_seconds))
            runtime_log_times.extend(t + 0.5 for t in range(15, min(90, capture_seconds)))
            runtime_log_times.sort()
            if args.scenario_plan or manifest.get('joint_performance', {}).get('swap_thread_accounting'):
                # A busy frame timeline can overwrite a touch marker in under half a second.
                runtime_log_times = list(range(2, min(20, capture_seconds)))
                runtime_log_times.extend(t / 4 for t in range(80, capture_seconds * 4))
            runtime_frame_times = list(range(21, capture_seconds - 2, 3))
        runtime_log_saved = False
        next_match_check = 5
        stop_acknowledged = None
        next_stop_sample = None
        wifi_exit_deadline = 0
        stop_sample_count = 0
        if args.runtime_logs and gpu_stages:
            runtime_log_saved = sample_runtime_log('head', 'runtime-log-head.txt')
        # Poll the running kernel directly during the initial GPU batch. Asking an
        # absent UEFI endpoint for logs can spend seconds waiting for enumeration.
        stage_deadline = min(deadline, run_started + 12)
        trace_init = direct and 'ace6_gpu_trace=1' in manifest.get('boot_args', '').split()
        if trace_init:
            stage_deadline = min(deadline, run_started + 18)
        detail_names = {17: 'cp', 18: 'zap'}
        detail_sample = 0
        detail_next = 0
        traced = set()
        while gpu_stages and time.monotonic() < stage_deadline and sample_gpu_stage():
            elapsed = time.monotonic() - run_started
            stage = gpu_stages[-1]['stage']
            if trace_init and stage > 0 and stage not in traced:
                traced.add(stage)
                runtime_log_saved |= sample_runtime_log('tail', f'runtime-log-init-{stage:02d}.txt')
                detail_sample = 0
                detail_next = elapsed + 0.28
            elif trace_init and stage in detail_names and elapsed >= detail_next and detail_sample < 14:
                detail_sample += 1
                detail_next = elapsed + 0.28
                name = f'runtime-log-{detail_names[stage]}-{detail_sample:02d}.txt'
                runtime_log_saved |= sample_runtime_log('tail', name)
            sample_scheduled_log(elapsed)
            time.sleep(0.05)
        while time.monotonic() < deadline:
            runtime_alive = stop_acknowledged is not True and args.runtime_usb and sample_gpu_stage()
            elapsed = time.monotonic() - run_started
            if runtime_alive:
                sample_scheduled_log(elapsed)
            if args.runtime_frames and runtime_alive and runtime_frame_times and elapsed >= runtime_frame_times[0]:
                del runtime_frame_times[:bisect_right(runtime_frame_times, elapsed)]
                sample_runtime_frames()
            # Scheduled tails already check the desktop markers. Avoid a second
            # 64 KiB read until we actually have a reason to request a stop.
            awaiting_desktop = profile_direct and args.active_return_desktop and not (matched_tail or gestures_done)
            if (runtime_alive and not awaiting_desktop and runtime_error is None and stop_acknowledged is None
                    and args.active_return_after is not None and elapsed >= args.active_return_after):
                stop_acknowledged = request_active_return()
                if stop_acknowledged and args.runtime_logs:
                    # The UFS driver keeps the live endpoint for one second
                    # after restoring the request list. Sample before probing
                    # the absent loader to catch that final console window.
                    if direct and manifest.get('data_mode') == 'apfs-rw':
                        until = min(deadline, time.monotonic() + 4)
                        while time.monotonic() < until and sample_gpu_stage():
                            try:
                                tail = receive_runtime_blob('log-tail')
                            except (RuntimeError, subprocess.TimeoutExpired, ValueError):
                                break
                            if b'ace6-ufs: Data sync us=' in tail:
                                (args.output / 'runtime-log-after-stop-sync.txt').write_bytes(tail)
                            if b'ace6-ufs: Data exit ' in tail:
                                (args.output / 'runtime-log-after-stop-ufs.txt').write_bytes(tail)
                                host_event('Verified UFS exit snapshot')
                                if manifest.get('joint_performance', {}).get('ufs_exit_log_ack'):
                                    try:
                                        fastboot(XNU_USB_SERIAL, 'oem', 'ufs-log-received', timeout=1)
                                        host_event('XNU acknowledged receipt of UFS exit log')
                                    except (RuntimeError, subprocess.TimeoutExpired) as error:
                                        host_event(f'XNU exit log receipt not acknowledged: {error}')
                                break
                            time.sleep(0.08)
                    next_stop_sample = time.monotonic() + (0.15 if wifi_run else 3)
                    if wifi_run:
                        wifi_exit_deadline = min(deadline, time.monotonic() + 4)
            if (profile_direct or wifi_run) and runtime_alive and stop_acknowledged is None:
                # A live XNU endpoint owns USB. Probing the absent loader on each
                # iteration lost two console windows during SpringBoard startup.
                now = time.monotonic() - run_started
                wake = now + 0.25
                if args.runtime_logs and runtime_log_times:
                    wake = min(wake, runtime_log_times[0])
                if args.runtime_frames and runtime_frame_times:
                    wake = min(wake, runtime_frame_times[0])
                time.sleep(max(0, wake - now))
                continue
            if next_stop_sample is None or time.monotonic() >= wifi_exit_deadline:
                try:
                    if int(getvar(RAM_SERIAL, 'log-bytes', timeout=0.5), 16) > 0:
                        host_event(f'UEFI final log is available at {time.monotonic() - run_started:.3f}s after run')
                        break
                except (RuntimeError, subprocess.TimeoutExpired, ValueError):
                    pass
            # An acknowledged request may still be waiting for GPU retirement.
            # Keep only the first and latest verified console tails during that
            # interval. Probe UEFI first and never send another stop command.
            if next_stop_sample is not None and time.monotonic() >= next_stop_sample:
                if sample_gpu_stage():
                    try:
                        tail = receive_runtime_blob('log-tail')
                    except (RuntimeError, subprocess.TimeoutExpired, ValueError) as error:
                        host_event(f'Post-stop snapshot unavailable: {error}')
                    else:
                        name = 'runtime-log-after-stop-' + ('latest' if stop_sample_count else 'first') + '.txt'
                        (args.output / name).write_bytes(tail)
                        stop_sample_count += 1
                        host_event(f'Verified post-stop snapshot {stop_sample_count} in {name}')
                        if wifi_run and (b'ace6-wifi: PERST asserted and WLAN_EN low' in tail or
                                         b'ace6-wifi: endpoint reset' in tail):
                            (args.output / 'runtime-log-after-stop-wifi.txt').write_bytes(tail)
                            host_event('Verified Wi-Fi exit snapshot')
                            next_stop_sample = None
                    if next_stop_sample is not None:
                        next_stop_sample = time.monotonic() + (0.15 if wifi_run else 5)
                elif time.monotonic() >= wifi_exit_deadline:
                    next_stop_sample = None
                else:
                    next_stop_sample = time.monotonic() + 0.15
            if next_stop_sample is not None and time.monotonic() < wifi_exit_deadline:
                time.sleep(0.05)
                continue
            if probe(android_booted) == '1':
                if direct and stop_acknowledged and runtime_log_saved and runtime_error is None:
                    # Reset is the safe exit when the GMU retains memory. ACK only
                    # confirms receipt, never successful retirement or the reset cause.
                    if args.runtime_frames and not saved_frames:
                        raise RuntimeError('Android restarted without any Direct Metal framebuffer samples')
                    message = 'Android after acknowledged stop, runtime logs only, reset cause and teardown unverified'
                    host_event(message)
                    print(message, flush=True)
                    if args.screenshot:
                        raise RuntimeError('UEFI screenshot unavailable after reset')
                    return
                for name in ('first', 'latest'):
                    snapshot = args.output / f'runtime-log-after-stop-{name}.txt'
                    if snapshot.exists():
                        tail = snapshot.read_text(encoding='utf-8', errors='replace')
                        if 'ACE6 DESKTOP GPU RETIRE safe=0' in tail:
                            host_event('GPU retirement failed in ' + snapshot.name)
                            raise RuntimeError('Android restarted after incomplete GPU retirement in ' + snapshot.name)
                raise RuntimeError('Android restarted before the RAM boot log was recovered')
            time.sleep(0.25 if time.monotonic() < stage_deadline else 1)
        else:
            raise RuntimeError('timed out waiting for the RAM boot log return')
        returned_log = receive_log()
        if args.screenshot:
            receive_screenshot()
        if runtime_error is not None:
            raise runtime_error
        if args.runtime_logs and not runtime_log_saved:
            raise RuntimeError('no running XNU console snapshot was recovered')
        if args.runtime_frames and not saved_frames:
            raise RuntimeError('no running XNU framebuffer snapshot was recovered')
        if args.runtime_usb:
            log = returned_log.read_text(encoding='utf-8', errors='replace')
            method = runtime_return_method(log)
            if method is None or not re.search(
                r'ace6-usb: quiesced started=1 [^\r\n]*\bquiet=1 pages=0 errors=0\b', log
            ):
                raise RuntimeError('XNU log did not confirm orderly USB teardown with zero live DMA pages and errors')
            if args.active_return_desktop and not direct:
                retired = verify_desktop_retirement(log)
                host_event(f"Desktop GPU retired {retired['completed']} submissions at fence {retired['fence']}")
            host_event(f'XNU return confirmed via {method}')
            print(f'XNU return confirmed via {method}', flush=True)
    finally:
        boot_error = sys.exception()
        try:
            if not leave_running:
                restore_android(slot)
            if ramlog and not leave_running:
                try:
                    host_event(ramlog['collect'](args.tools / 'adb.exe', args.serial, args.output))
                except (OSError, ValueError, subprocess.SubprocessError) as error:
                    host_event(f'RAM exit log unavailable: {error}')
        except (RuntimeError, subprocess.TimeoutExpired) as recovery_error:
            if boot_error is None:
                raise
            boot_error.add_note(f'Android recovery also failed: {recovery_error}')
        finally:
            # A GPU reset may leave only partial snapshots. Keep the performance
            # report even then, without hiding a failed boot or recovery.
            if direct and 'touch_lat=1' in manifest.get('boot_args', '').split():
                try:
                    report = runpy.run_path(str(Path(__file__).parent / 'gpu/direct-metal/performance.py'))
                    report['analyze'](args.output)
                except Exception as error:
                    print(f'Performance processing failed: {error}', file=sys.stderr)


if __name__ == '__main__':
    main()
