#!/usr/bin/env python3
"""Assemble a Direct Metal XNUP, without a second copy of the resident System image."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import runpy
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
BOARD = HERE.parents[1]
KERNEL = BOARD.parents[1]
PROJECT = KERNEL.parent
USERLAND = PROJECT / 'hackios-xnu-userland/userland/src'
RUNTIME = USERLAND / 'ace6'
P = runpy.run_path(str(HERE.parent / 'package-turnip-ios26.py'))
RESIDENT = P['WORK'] / 'ace6-23g90-resident'
FW = Path(os.environ.get('ACE6_DEVICE_INFO', PROJECT / 'device-info')) / 'gpu-android-v1/firmware'
VT_SOURCE = KERNEL / 'common/userland/userland/src'
VT_HEADER = KERNEL / 'xnu26/files/bsd/sys'
VT_LIBRARY = 'lib/libhakios-vt.dylib'
TORCH_LIBRARY = 'lib/libhakios-torch.dylib'
AMBIENT_LIBRARY = 'lib/libace6-ambient-brightness.dylib'
SSC_REGISTRY = 'fw/ace6-ssc.bin'
ENVIRONMENT_MARKER = 'etc/ace6-environment'
VPU_FIRMWARE = 'fw/vpu35_4v.mbn'
METAL = 'lib/AnnibaleMetal.bundle/AnnibaleMetal'
LIBS = ('lib/libannibaleair.dylib', 'lib/libannibalemetal.dylib',
        'lib/libannibale-sbmetal-experiment.dylib', METAL)
FUNCTION_REFLECTION = {b'rwa_function_get_reflection', b'rwa_function_reflection_destroy'}
REGISTER = '/hakios/' + LIBS[2] + ' SpringBoard backboardd iconservicesagent MercuryPosterExtension\n'
GPU_ARGS = ('ace6_usb=1 adreno8=23 adreno8_pause=0 adreno8_fine=0 adreno8_watch=0 '
            'adreno8_keep=1 adreno8_return=0 adreno8_speed=14 adreno8_secure_preflight=4 '
            'adreno8_inflight=4 gpu_coherent=1 metal=1 metal_native=1 '
            'fb_dcs=4 fb_flip=2 fb_rows=0 fb_beat=0 fb_threads=2 fb_hz=120 fb_ca_hz=120 '
            'fbwidth=1272 fbheight=2800 fbpitch=455 dl_max=1 sample=0 ace6_direct_capture=1')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def battery_usage_boot_args(cmdline, kernel):
    require(b'ace6-smc: registered read-only empty key catalogue' in kernel,
            '--battery-usage requires a kernel with finite SMC enumeration')
    require(b'exec_deny\0' in kernel,
            '--battery-usage requires a kernel with the exec_deny tunable')
    args = cmdline.split()
    require(not any(arg.partition('=')[0] == 'exec_deny' for arg in args),
            '--battery-usage conflicts with an explicit exec_deny argument')
    # These consumers use XNU's numeric boot-arg parser, where a bare name is 1.
    # Keep their values while making space for the stock PowerLog launch policy.
    one = {'cpufreq=1', 'ace6_nvram=1', 'ace6_ufs_mutex=1', 'speaker=1', 'ace6_panel_sleep=1'}
    args = [arg[:-2] if arg in one else arg for arg in args]
    # The common kernel otherwise refuses the Lite executable before it can listen.
    return ' '.join([*args, 'exec_deny='])


def sha(path):
    with path.open('rb') as fp:
        return hashlib.file_digest(fp, 'sha256').hexdigest()


def build_video_toolbox(destination):
    """Build the Ace 6 VT bridge from the checked-out source tree."""
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = Path(os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk'))
    dylib_ld = Path(os.environ.get(
        'DARWIN_DYLIB_LD',
        '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld'))
    sources = [VT_SOURCE / 'videotoolbox_iris.c', VT_SOURCE / 'videotoolbox_avc.mm']
    require(all(source.is_file() for source in sources), 'missing Ace 6 VideoToolbox sources')
    destination.parent.mkdir(parents=True, exist_ok=True)
    command = [str(clang), '-target', 'arm64e-apple-ios26.5', '-isysroot', str(sdk),
               '-Os', '-fblocks', '-Wno-four-char-constants', '-DACE6_AVC',
               '-dynamiclib', f'-fuse-ld={dylib_ld}', '-Wl,-adhoc_codesign',
               '-iquote', str(VT_HEADER), '-framework', 'Foundation',
               '-framework', 'CoreFoundation', '-framework', 'CoreMedia',
               '-framework', 'CoreVideo', '-framework', 'VideoToolbox',
               '-framework', 'IOSurface', '-install_name',
               '/hakios/' + VT_LIBRARY, *map(str, sources),
               '-o', str(destination)]
    subprocess.run(command, check=True)
    require(destination.is_file() and destination.stat().st_size > 0,
            'VideoToolbox bridge was not produced')


def stage_torch_bridge(tree, enabled):
    destination = tree / TORCH_LIBRARY
    conf = tree / 'etc/inject.conf'
    name = '/hakios/' + TORCH_LIBRARY
    registrations = [line for line in conf.read_text().splitlines(keepends=True)
                     if line.split(maxsplit=1)[:1] != [name]]
    if enabled:
        clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
        sdk = Path(os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk'))
        dylib_ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
        destination.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(clang), '-target', 'arm64e-apple-ios26.5', '-isysroot', str(sdk), '-Os',
                        '-Wall', '-Wextra', '-Werror', '-fobjc-arc', '-dynamiclib', f'--ld-path={dylib_ld}',
                        '-Wl,-adhoc_codesign', '-framework', 'Foundation', '-install_name', name,
                        str(VT_SOURCE / 'ace6_torch_bridge.m'), '-o', str(destination)], check=True)
        registrations.insert(0, f'{name} cameracaptured mediaserverd' + chr(10))
    else:
        destination.unlink(missing_ok=True)
    conf.write_text(''.join(registrations))
    require(conf.stat().st_size < 4096, 'inject.conf exceeds the XNU configuration buffer')
    return sha(destination) if enabled else None


def check_root(image, original, full=False):
    resident = runpy.run_path(str(BOARD / 'mkresident-ios26.py'))
    container = P['Container'](image)
    try:
        volume = P['pick_volume'](container, 'System')
        def read(path):
            found = volume.lookup('/' + path)
            require(found, f'missing {path}')
            return volume.inode(found[0]).contents()
        version = plistlib.loads(read('System/Library/CoreServices/SystemVersion.plist'))
        require(version['ProductBuildVersion'] == '23G90', 'wrong OS build')
        require(read('System/Library/Extensions/AnnibaleMetal.bundle') == b'/hakios/lib/AnnibaleMetal.bundle',
                'rebuild the expanded System image with ACE6_DIRECT_METAL=1')
        files = {}
        for name in resident['model_files'](original):
            content = read(name)
            require(content == (original / name).read_bytes(), name)
            files[name] = P['digest'](content)
        require(len(files) == 18, 'incomplete 23G90 Spotlight model set')
        shaders = {}
        required = resident['DIRECT_LIBS'] if full else resident['PORTRAIT_LIBS']
        for name in (*resident['common'].METAL_FILES, *required,
                     'System/Library/Frameworks/QuartzCore.framework/default.metallib'):
            content = read(name)
            # 23G90 also ships Mach-O and universal containers under this extension.
            require(content and content == (original / name).read_bytes(), name)
            shaders[name] = P['digest'](content)
        return files, shaders
    finally:
        container.close()


def check_boot(root, system):
    # Common flash_root() needs stage0, devfs and both mount points.
    boot, full = P['Container'](root), P['Container'](system)
    try:
        small = P['pick_volume'](boot, 'Boot')
        large = P['pick_volume'](full, 'System')
        for name in ('/dev', '/flash', '/hakios', '/sbin/launchd'):
            require(small.lookup(name), f'missing Boot path {name}')
        cache = '/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64e'
        require(large.lookup('/sbin/launchd.darwin') and large.lookup(cache),
                'need a combined native System volume with its dyld cache')
        require(not large.lookup('/private/ramboot'), 'reserved RAM boot mount point already exists')
        def stage0(volume):
            return volume.inode(volume.lookup('/sbin/launchd')[0]).contents()
        require(stage0(small) == stage0(large) and b'/hakios/sbin/init' in stage0(small), 'different stage0')
    finally:
        boot.close()
        full.close()


def stage_speaker_firmware(source, destination):
    layout = (BOARD / 'power/AdspFirmwareLayout.h').read_text()
    expected = re.search(r'ACE6_ADSP_FW_SHA256_BYTES \{([^}]+)\}', layout).group(1)
    expected = bytes(int(value, 0) for value in expected.split(',')).hex()
    if tarfile.is_tarfile(source):
        with tarfile.open(source) as archive:
            members = sorted(archive.getmembers(), key=lambda member: member.name)
            require(len(members) == len({member.name for member in members}) == 58,
                    'incomplete PLQ110 ADSP firmware archive')
            require(all(member.isfile() and 0 < member.size < 64 << 20 and
                        re.fullmatch(r'adsp(?:_dtb)?\.(?:mdt|b[0-9]{2})', member.name) for member in members)
                    and sum(member.size for member in members) < 64 << 20,
                    'unexpected PLQ110 ADSP firmware member')
            table_bytes = 64 * len(members)
            data_start = (64 + table_bytes + 4095) & ~4095
            blob = bytearray(data_start)
            for index, member in enumerate(members):
                data = archive.extractfile(member).read()
                offset = (len(blob) + 15) & ~15
                blob.extend(bytes(offset - len(blob)))
                blob.extend(data)
                struct.pack_into('<16sQQ32s', blob, 64 + index * 64, member.name.encode(),
                                 offset, len(data), hashlib.sha256(data).digest())
            blob.extend(bytes((-len(blob)) % 16384))
            struct.pack_into('<8sIIIIQ32s', blob, 0, b'ACE6ADSP', 1, len(members), table_bytes,
                             data_start, len(blob), hashlib.sha256(memoryview(blob)[64:]).digest())
        destination.write_bytes(blob)
    else:
        shutil.copyfile(source, destination)
    require(sha(destination) == expected, 'expected the PLQ110 ADSP firmware container')
    return expected


def rebuild_boot(root, system, original, tmp, output, dictionaries=False, speaker_firmware=None):
    # system-02 predates the UFS dictionary set. Carry it on the read-only
    # Boot volume until the next System deployment, outside the XNUP buffer.
    if dictionaries:
        resident = runpy.run_path(str(BOARD / 'mkresident-ios26.py'))
        container = P['Container'](system)
        try:
            volume = P['pick_volume'](container, 'System')
            require(not volume.lookup('/System/Library/LinguisticData'), 'System already has dictionaries')
        finally:
            container.close()
    tree = tmp / 'boot'
    for name in ('sbin', 'dev', 'flash', 'hakios'):
        (tree / name).mkdir(parents=True)
    boot = P['Container'](root)
    try:
        volume = P['pick_volume'](boot, 'Boot')
        stage = tree / 'sbin/launchd'
        stage.write_bytes(volume.inode(volume.lookup('/sbin/launchd')[0]).contents())
        stage.chmod(0o755)
    finally:
        boot.close()
    if dictionaries:
        resident['stage_dictionaries'](original, tree / 'LinguisticData')
    if speaker_firmware:
        (tree / 'fw').mkdir()
        shutil.copyfile(speaker_firmware, tree / 'fw/ace6-adsp.bin')
    subprocess.run([sys.executable, P['APFS_TOOLS'] / 'mkapfs.py', '-z', '--plain', 'fw', '-o', output,
                    f'Boot={tree}'], env={**os.environ, 'APFS_WORKERS': '4'}, check=True)
    size = (output.stat().st_size + 16383) & ~16383
    require(size <= 0x138000000, 'Boot APFS exceeds the RAM window')
    os.truncate(output, size)
    check_boot(output, system)
    if speaker_firmware:
        container = P['Container'](output)
        try:
            volume = P['pick_volume'](container, 'Boot')
            inode = volume.inode(volume.lookup('/fw/ace6-adsp.bin')[0])
            require(not inode.decmpfs and P['digest'](inode.contents()) == sha(speaker_firmware),
                    'ADSP firmware APFS readback mismatch')
        finally:
            container.close()
    return size


def check_libs(tree):
    exports = {name[1:] for name in subprocess.check_output(
        ['llvm-nm', '-gjU', tree / LIBS[0]]).splitlines()}
    required = set()
    for name in LIBS:
        data = (tree / name).read_bytes()
        magic, cpu, sub, kind = struct.unpack_from('<4I', data)
        require((magic, cpu, sub & 0xffffff, kind) == (0xfeedfacf, 0x100000c, 2, 8 if name == METAL else 6), name)
        require(b'/annibale/lib/' not in data and b'libvulkan' not in data, 'wrong backend path')
        if name != METAL:
            require(('/hakios/' + name).encode() in data, 'invalid install path')
        if name != LIBS[0]:
            imports = set(re.findall(rb'\x00(rwa_\w+)(?=\x00)', data))
            if name in (METAL, LIBS[1]):
                require(FUNCTION_REFLECTION <= imports, f'{name} lacks stitchable function reflection')
            required.update(imports)
            require(b'/hakios/lib/libannibaleair.dylib' in data, 'missing AIR path')
    require(b'rwa_compute_get_reflection' in exports and b'rwa_texture_rotate' in required and not required - exports,
            f'bad AIR/Metal pair: {required - exports}')
    return len(required)


def data_identity(directory, system_hash):
    layout = json.loads((directory / 'post-reboot.json').read_text())
    # System upgrades keep the original Data provisioning record and rollback image.
    active = directory / 'ufs-deployment-current.json'
    if not active.exists():
        active = directory / 'ufs-deployment-01.json'
    receipt = json.loads(active.read_text())
    require(layout['model'] == 'PLQ110' and layout['gpt_readback'] and
            receipt['darwin']['node'] == layout['partitions']['darwin']['node'] == 'sda16' and
            receipt['darwin']['direct_readback_verified'] and receipt['darwin']['sha256'] == system_hash,
            'expected a verified PLQ110 System deployment')
    head = (directory / 'proposed-head.bin').read_bytes()
    require(hashlib.sha256(head).hexdigest() == layout['current_gpt_sha256'][0], 'unverified GPT')
    entries, stride, crc = struct.unpack_from('<III', head, 4096 + 80)
    require(entries == 32 and stride == 128 and zlib.crc32(head[8192:12288]) == crc, 'unexpected GPT table')
    var = layout['partitions']['darwin_var']
    deployed = receipt['darwin_var']
    entry = head[8192 + 16 * stride:8192 + 17 * stride]
    start, end = struct.unpack_from('<QQ', entry, 32)
    count = end - start + 1
    require(entry[56:].decode('utf-16-le').rstrip('\0') == 'darwin_var' and
            var['node'] == deployed['node'] == 'sda17' and deployed['direct_readback_verified'] and
            start == var['start_lba'] and end == var['end_lba'] and count == deployed['container_blocks']
            and count * 4096 == var['bytes'], 'Data partition mismatch')
    with gzip.open(directory / 'darwin-var-empty-apfs-512m.gz', 'rb') as fp:
        header = fp.read(4096)
    require(hashlib.sha256(header).hexdigest() == deployed['superblock_sha256'] and
            struct.unpack_from('<4sIQ', header, 32) == (b'NXSB', 4096, count) and any(header[72:88]),
            'unverified Data superblock')
    return dict(data_mode='apfs-rw', data_uuid_crc32=f'{zlib.crc32(header[72:88]):08x}',
                data_start=start, data_blocks=count, gpt_crc32=f'{crc:08x}')


def restore_resident_locationd(jobs, original, volume):
    # System03 contains locationd, but its prebuilt UFS launchd cache omits the job.
    label = 'com.apple.locationd'
    executable = '/usr/libexec/locationd'
    if any(job.get('Label') == label for job in jobs.values()) or not volume.lookup(executable):
        return
    path = f'/System/Library/LaunchDaemons/{label}.plist'
    job = plistlib.loads((original / path.lstrip('/')).read_bytes())
    require(job.get('Label') == label and job.get('ProgramArguments') == [executable],
            'unexpected 23G90 locationd job')
    require({'com.apple.locationd.spi', 'com.apple.locationd.synchronous'} <= job.get('MachServices', {}).keys(),
            '23G90 locationd job lacks CoreMotion Mach services')
    jobs[path] = job


def restore_resident_powerlog(jobs, original, volume):
    services = {
        'PerfPowerServices': {'com.apple.powerlog-GRRRR-Lite', 'com.apple.powerlog.plxpclogger.xpc',
                              'com.apple.powerlog_mover'},
        'PerfPowerServicesExtended': {'com.apple.powerlog-GRRRR-FULL', 'com.apple.powerlogd.XPCService.xpc'},
    }
    restored = {}
    for name, endpoints in services.items():
        label = f'com.apple.{name}'
        path = f'/System/Library/LaunchDaemons/{label}.plist'
        executable = f'/usr/libexec/{name}'
        job = plistlib.loads((original / path.lstrip('/')).read_bytes())
        require(job.get('Label') == label and job.get('ProgramArguments') == [executable] and
                volume.lookup(executable), f'23G90 {name} job or executable missing')
        require(all(job.get('MachServices', {}).get(endpoint) is True for endpoint in endpoints),
                f'23G90 {name} Mach services missing')
        for other_path, other in {**jobs, **restored}.items():
            if other_path == path:
                require(other.get('Label') == label, f'unexpected launchd job at {path}')
            else:
                require(other.get('Label') != label and
                        not (job['MachServices'].keys() & other.get('MachServices', {}).keys()),
                        f'conflicting launchd service for {label} at {other_path}')
        # Lite records usage from startup. Extended follows the stock PathState handoff.
        restored[path] = job
    jobs.update(restored)


def stage_job_cache(system, tree, original, tap_args=None, wifi=False, wifi_test=False, ipa=None,
                    battery_usage=False):
    # Existing UFS installations have the original job cache. Use common's
    # bindfs layout so the board job list can be updated with the RAM payload.
    container = P['Container'](system)
    try:
        volume = P['pick_volume'](container, 'System')
        directory = volume.lookup('/System/Library/xpc')[0]
        target = tree / 'xpc'
        target.mkdir()
        for name, oid, kind in volume.dir_entries(directory):
            require(kind == 8 and Path(name).name == name, 'unexpected xpc entry')
            content = volume.inode(oid).contents()
            if name == 'launchd.plist':
                cache = plistlib.loads(content)
                jobs = cache['LaunchDaemons']
                removed = jobs.pop('/System/Library/LaunchDaemons/com.apple.nearbyd.plist', None)
                require(removed is None or removed['Label'] == 'com.apple.nearbyd', 'unexpected UWB job')
                require(jobs and all(job.get('Label') != 'com.apple.nearbyd' for job in jobs.values()),
                        'unexpected UWB job alias')
                restore_resident_locationd(jobs, original, volume)
                if battery_usage:
                    restore_resident_powerlog(jobs, original, volume)
                if wifi:
                    labels = {job.get('Label') for job in jobs.values()}
                    for label in ('com.apple.wifid', 'com.apple.wifip2pd', 'com.apple.configd'):
                        if label in labels:
                            continue
                        job_path = f'System/Library/LaunchDaemons/{label}.plist'
                        job = plistlib.loads((original / job_path).read_bytes())
                        require(job.get('Label') == label, f'unexpected launchd label for {label}')
                        # Match common's mkjobs.py for explicitly selected jobs.
                        job.pop('_LimitLoadToDeviceTree', None)
                        job.pop('_Conclave', None)
                        job.update(StandardErrorPath='/dev/console', StandardOutPath='/dev/console')
                        jobs['/' + job_path] = job
                if tap_args is not None:
                    label = 'org.hakios.ace6.performance'
                    require(all(job.get('Label') != label for job in jobs.values()), 'duplicate performance job')
                    jobs[f'/System/Library/LaunchDaemons/{label}.plist'] = dict(
                        Label=label, ProgramArguments=['/hakios/sbin/performance-touch', *tap_args],
                        RunAtLoad=True, UserName='root', ProcessType='Interactive',
                        StandardOutPath='/dev/console', StandardErrorPath='/dev/console')
                if wifi:
                    label = 'com.hakios.wifi'
                    job = plistlib.loads((P['COMMON'] / 'userland/userland/launchd/wifi.plist').read_bytes())
                    require(job['Label'] == label and job['ProgramArguments'] == ['/hakios/bin/net_test', 'wifi'],
                            'common Wi-Fi configuration job changed')
                    jobs[f'/System/Library/LaunchDaemons/{label}.plist'] = job
                if wifi_test:
                    label = 'org.hakios.ace6.wifi-test'
                    jobs[f'/System/Library/LaunchDaemons/{label}.plist'] = dict(
                        Label=label, ProgramArguments=['/hakios/sbin/wifi-test'],
                        StartInterval=25, UserName='root',
                        StandardOutPath='/dev/console', StandardErrorPath='/dev/console')
                if ipa:
                    ipa['add_job'](jobs)
                content = plistlib.dumps(cache, fmt=plistlib.FMT_BINARY)
            (target / name).write_bytes(content)
        require((target / 'launchd.plist').is_file(), 'missing launchd cache')
    finally:
        container.close()


def build_ufs_init(tmp, dest, shader_cache=False, extended_cache=False, presentation_perf=False,
                   full_perf=False, wifi=False):
    common = P['COMMON']
    mini = common / 'lib/libmini'
    init = RUNTIME / 'init.c'
    definitions = [
        '-D' + name for enabled, name in (
            (shader_cache, 'ACE6_SHADER_CACHE'),
            (extended_cache, 'ACE6_EXTENDED_SHADER_CACHE'),
            (presentation_perf, 'ACE6_PRESENTATION_PERF'),
            (full_perf, 'ACE6_FULL_PERFORMANCE'),
            (wifi, 'ACE6_WIFI'),
        ) if enabled
    ]
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('ROOT_LD', '/opt/unixnu-linux/CommandLineTools/usr/bin/ld')
    objects = []
    for source in (init, mini / 'mini.c', mini / 'start.S'):
        obj = tmp / (source.stem + '.o')
        subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
                        '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-I', mini,
                        *definitions, '-I', common, '-I', common / 'init', '-c', source, '-o', obj], check=True)
        objects.append(obj)
    subprocess.run([ld, '-static', '-arch', 'arm64e', '-platform_version', 'ios', '26.5', '26.5',
                    '-e', '_start', '-adhoc_codesign', '-no_fixup_chains', '-pagezero_size',
                    '0x100000000', '-o', dest, *objects], check=True)


def build_input_bridge(tmp, dest, script_timeline, trace_screenshot):
    source = P['COMMON'] / 'userland/userland/src'
    inject = RUNTIME / 'inject26.c'
    definitions = [
        '-D' + name for enabled, name in (
            (script_timeline, 'ACE6_SCRIPT_TIMELINE'),
            (trace_screenshot, 'ACE6_TRACE_SCREENSHOT'),
        ) if enabled
    ]
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    swaps = ('SwapBegin', 'SwapEnd', 'SwapSetLayer', 'SwapSetEventWait', 'SwapSetEventSignal')
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os', '-fblocks',
                    '-dynamiclib', f'-fuse-ld={ld}', '-Wl,-adhoc_codesign', '-I', source, '-I', BOARD / 'input', '-I', HERE,
                    '-iquote', VT_HEADER, '-iquote', P['COMMON'] / 'drivers/board',
                    '-framework', 'CoreFoundation', '-framework', 'IOKit', '-framework', 'IOSurface',
                    '-lobjc', '-install_name', '/hakios/lib/libhakios26.dylib', *definitions,
                    *(f'-Wl,-U,_IOMobileFramebuffer{name}' for name in swaps), inject, '-o', dest], check=True)


def build_screenshot_log(tmp, dest):
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    source = RUNTIME / 'screenshot-oslog.c'
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os', '-fblocks',
                    '-dynamiclib', f'-fuse-ld={ld}', '-Wl,-adhoc_codesign',
                    '-DOSLOG_MASK_PRIVATE', '-DOSLOG_LINES=256',
                    '-DOSLOG_MATCH=":Snapshotting]|:Capture]|:Screenshot]|Snapshot button triggering|screen capture|ScreenCapture|Render server|RenderDisplay|display snapshot|render_display|CASRender|CARenderServer|[com.apple.QuartzCore:|[com.apple.CoreAnimation:"',
                    '-framework', 'CoreFoundation', '-lobjc',
                    '-install_name', '/hakios/lib/' + dest.name, source, '-o', dest], check=True)


def stage_environment(tree, registry=None):
    """Stage the PLQ110 registry, SSC flag and BackBoard profile as a unit."""
    registry_path = tree / SSC_REGISTRY
    conf = tree / 'etc/inject.conf'
    name = '/hakios/' + AMBIENT_LIBRARY
    lines = [line for line in conf.read_text().splitlines()
             if line.split(maxsplit=1)[:1] != [name]]
    if registry is None and registry_path.is_file():
        registry = registry_path
    if registry is None:
        (tree / ENVIRONMENT_MARKER).unlink(missing_ok=True)
        (tree / AMBIENT_LIBRARY).unlink(missing_ok=True)
        conf.write_text(''.join(line + '\n' for line in lines))
        return {}

    require(registry.is_file() and 8 <= registry.stat().st_size <= (4 << 20),
            'missing or oversized PLQ110 SSC registry')
    with registry.open('rb') as stream:
        magic, entries = struct.unpack('<4sI', stream.read(8))
    require(magic == b'SSR1' and 0 < entries <= 1024, 'invalid PLQ110 SSC registry header')
    if registry != registry_path:
        shutil.copyfile(registry, registry_path)
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
                    '-Wall', '-Wextra', '-Werror', '-dynamiclib', f'--ld-path={ld}', '-Wl,-adhoc_codesign',
                    '-framework', 'CoreFoundation', '-lobjc', '-install_name', name,
                    RUNTIME / 'ambient-brightness.c', '-o', tree / AMBIENT_LIBRARY], check=True)
    lines.append(f'{name} backboardd')
    conf.write_text(''.join(line + '\n' for line in lines))
    require(conf.stat().st_size < 4096, 'inject.conf exceeds the XNU configuration buffer')
    (tree / ENVIRONMENT_MARKER).write_text('1\n')
    return {path: sha(tree / path) for path in (AMBIENT_LIBRARY, SSC_REGISTRY, ENVIRONMENT_MARKER)}


def touch_arguments(cmd, fast, kernel):
    if not fast:
        return cmd
    require(b'ace6-touch: report GPIO half_us=' in kernel, 'kernel lacks S3910 report timing selection')
    require(re.search(r'(?:^| )ace6_perf=[1-9]\d*(?: |$)', cmd),
            '--fast-touch requires adaptive touch polling')
    return cmd + ' ts_fast=1'


def dpu_arguments(cmd, mode, kernel):
    if mode is None:
        return cmd
    require(b'fb dpu: slots=' in kernel, 'kernel lacks PLQ110 DPU slot reporting')
    require(' fb_flip=2 ' in cmd, 'DPU profiles require the two-slot base configuration')
    if mode == 'mix':
        require(b'fb dpu: mix=' in kernel and b'blend_dpu' in kernel, 'kernel lacks DPU layer mixing')
        require(' fb_rows=0 ' in cmd, 'DPU layer mixing requires full-frame writes')
        return cmd.replace(' fb_flip=2 ', ' fb_flip=4 ')
    if mode == 'triple':
        require(' fb_rows=0 ' in cmd, 'three-slot scanout requires full-frame writes')
        return cmd.replace(' fb_flip=2 ', ' fb_flip=3 ')
    require(mode == 'scale' and b'fb_dpu_scale' in kernel, 'missing QSEED scaler')
    # The kernel defaults to dirty rows. Reuse the space in the boot string.
    return re.sub(r' fb_rows=[01] ', ' fb_dpu_scale=1 ', cmd)


def kernel_tap_arguments(script):
    args = []
    first_wait = True
    for lineno, line in enumerate(script.splitlines(), 1):
        fields = line.split()
        if not fields or fields[0].startswith('#'):
            continue
        if fields[0] == 'wait' and len(fields) == 2:
            seconds = float(fields[1])
            require(0 <= seconds <= 60, f'invalid wait on line {lineno}')
            # The prior run started backboardd's 25-second wait around 26s in XNU time.
            args.extend(['wait-boot' if first_wait else 'wait', str(seconds + 26 if first_wait else seconds)])
            first_wait = False
        elif fields[0] == 'swipe' and len(fields) == 6 and not first_wait:
            coords = [float(value) / 100 for value in fields[1:5]]
            duration = int(fields[5])
            require(all(0 <= coord <= 1 for coord in coords) and 1 <= duration <= 5000,
                    f'invalid swipe on line {lineno}')
            args.extend(['scene', str(lineno), *map(str, coords), str(duration)])
        else:
            raise ValueError(f'expected a wait or swipe on line {lineno}')
    require(1 <= args.count('scene') <= 64, 'expected 1 to 64 kernel touch gestures')
    return args


def build_kernel_touch(tmp, dest, qualify=False):
    source = P['COMMON'] / 'userland/userland/src'
    player = RUNTIME / 'rwtouch.c'
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    build = [clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
             f'-fuse-ld={ld}', '-Wl,-adhoc_codesign']
    if qualify:
        build.append('-DACE6_QUALIFY_PERFORMANCE')
        subprocess.run([*build, '-Wall', '-Werror', RUNTIME / 'PerformanceQualification.c',
                        '-o', dest.parent / 'performance-qualification'], check=True)
    subprocess.run([*build, '-I', source, player, '-o', dest], check=True)


def build_shader_cache_registration(tmp, dest, extended_cache=False, presentation_perf=False,
                                    pipeline_cache=False):
    source = USERLAND / 'shader-registration/sb_metal_experiment.m'
    clang = Path(os.environ.get('CC_IOS', '/opt/unixnu-linux/llvm/bin/clang'))
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.0', '-isysroot', sdk, '-Os',
                    f'-fuse-ld={ld}', '-Wl,-adhoc_codesign', '-fno-objc-arc', '-fblocks',
                    '-framework', 'Foundation', '-framework', 'IOKit', '-framework', 'Metal',
                    '-framework', 'UIKit', '-lobjc', '-I', RUNTIME, '-dynamiclib',
                    *(['-DACE6_EXTENDED_SHADER_CACHE'] if extended_cache else []),
                    *(['-DACE6_PRIVATE_AIR_CACHE'] if presentation_perf else []),
                    *(['-DACE6_PRIVATE_PIPELINE_CACHE'] if pipeline_cache else []),
                    '-install_name', '/hakios/' + LIBS[2], source, '-o', dest], check=True)


def wifi_firmware(directory, qdss_required):
    provenance = json.loads((directory / 'provenance.json').read_text())
    bdf = provenance['bdf']
    require(provenance['model'] == 'PLQ110' and provenance['pci_id'] == '17cb:1107'
            and bdf == ('bdwlang.elf' if provenance['rfid'] == 5 else 'bdwlan.elf'), 'wrong Wi-Fi firmware board')
    files = provenance['files']
    required = {'amss20.bin', 'phy_ucode20.elf', 'regdb.bin', bdf}
    if qdss_required:
        required.add('qdss_trace_config_v2.cfg')
    require(set(files) == required, 'Wi-Fi firmware set does not match the kernel')
    for name, record in files.items():
        path = directory / name
        source = '/odm/etc/wifi/kiwi' if name in (bdf, 'regdb.bin') else '/vendor/firmware_mnt/image/kiwi'
        require(record['source'] == f'{source}/{name}', f'unexpected firmware source for {name}')
        require(0 < path.stat().st_size == record['size'] and sha(path) == record['sha256'], name)
    mac = (directory / 'mac').read_text().strip()
    require(re.fullmatch(r'(?:[0-9a-f]{2}:){5}[0-9a-f]{2}', mac) is not None, 'invalid Wi-Fi address format')
    address = bytes.fromhex(mac.replace(':', ''))
    require(any(address) and (address[0] & 1) == 0, 'invalid factory Wi-Fi address')
    return provenance, mac


def stage_wifi_config(tree, tmp):
    source = RUNTIME / 'net_test.m'
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    target = tree / 'bin/net_test'
    target.parent.mkdir(exist_ok=True)
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
                    f'--ld-path={ld}', '-Wl,-adhoc_codesign', '-fobjc-arc', '-framework', 'Foundation',
                    '-framework', 'SystemConfiguration', '-framework', 'Network', source, '-o', target], check=True)
    settings = 'lib/libace6-wifi-settings.dylib'
    barrier = RUNTIME / 'cb_barrier.c'
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os', '-dynamiclib',
                    f'--ld-path={ld}', '-Wl,-adhoc_codesign', '-fblocks', '-framework', 'CoreFoundation',
                    '-lobjc', '-install_name', '/hakios/' + settings,
                    BOARD / 'wifi/WifiSettings.c', barrier, '-o', tree / settings], check=True)
    conf = tree / 'etc/inject.conf'
    require(settings not in conf.read_text(), 'duplicate Wi-Fi Settings registration')
    with conf.open('a') as stream:
        stream.write(f'/hakios/{settings} Preferences\n')


def stage_wifi_test(tree, credentials):
    values = json.loads(credentials.read_text())
    ssid, password = (values[key].encode('ascii') for key in ('ssid', 'password'))
    fallback = values.get('fallback', '').encode('ascii')
    scan_frequency = values.get('scan_frequency')
    require(1 <= len(ssid) <= 32 and len(fallback) <= 32 and 8 <= len(password) <= 63,
            'invalid WPA2 test network profile')
    require(scan_frequency is None or isinstance(scan_frequency, int) and 2412 <= scan_frequency <= 7125,
            'invalid preferred Wi-Fi scan frequency')
    fixture = tree / 'fw/ace6-wifi-test.plist'
    profile = {'ssid': ssid.decode(), 'password': password.decode()}
    if scan_frequency is not None:
        hint = fixture.with_name('ace6-wifi-scan.bin')
        hint.write_bytes(struct.pack('<H', scan_frequency) + ssid)
        hint.chmod(0o600)
    if fallback and fallback != ssid:
        profile['fallback'] = fallback.decode()
    fixture.write_bytes(plistlib.dumps(profile, fmt=plistlib.FMT_BINARY))
    fixture.chmod(0o600)
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    target = tree / 'sbin/wifi-test'
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
                    f'--ld-path={ld}', '-Wl,-adhoc_codesign', '-fobjc-arc', '-fblocks', '-framework', 'Foundation',
                    '-framework', 'SystemConfiguration', BOARD / 'wifi/WifiLeaseProbe.m',
                    '-o', target], check=True)


def auxiliary(base, build, output, tmp, ufs_root=False, tap_script=None, kernel_taps=False,
              shader_cache=False, extended_cache=False, presentation_perf=False, pipeline_cache=False,
              full_perf=False, wifi=None, original=None, wifi_test=None, ipa=None, trace_screenshot=False,
              vpu_firmware=None, torch=False, ssc_registry=None, battery_usage=False):
    tree = tmp / 'aux'
    tree.mkdir()
    P['extract_auxiliary'](base / 'auxiliary.apfs', tree)
    (tree / 'taps.txt').unlink(missing_ok=True)
    (tree / 'sbin/performance-touch').unlink(missing_ok=True)
    tap_args = None
    if kernel_taps:
        tap_args = kernel_tap_arguments(tap_script.read_text(encoding='utf8'))
        build_kernel_touch(tmp, tree / 'sbin/performance-touch', full_perf)
    elif tap_script is not None:
        require(tap_script.is_file(), f'missing tap script: {tap_script}')
        shutil.copyfile(tap_script, tree / 'taps.txt')
    input_bridge = 'lib/libhakios26.dylib'
    build_input_bridge(tmp, tree / input_bridge, tap_script is not None and not kernel_taps, trace_screenshot)
    if ufs_root:
        build_ufs_init(tmp, tree / 'sbin/init', shader_cache, extended_cache, presentation_perf, full_perf, bool(wifi))
        stage_job_cache(base / 'system-23g90.apfs', tree, original, tap_args, wifi,
                        bool(wifi_test), ipa, battery_usage)
    require(not any('vulkan' in p.name.lower() or 'HakiosMetal' in p.name or p.name == 'rc.gpu'
                    for p in tree.rglob('*')), 'legacy graphics in base auxiliary image')
    keyboard = runpy.run_path(str(BOARD / 'seed-keyboard-ios26.py'))['seed_keyboard'](tree)
    conf = tree / 'etc/inject.conf'
    require('libhakios26.dylib backboardd SpringBoard' in conf.read_text()
            and 'sbmetal' not in conf.read_text(), 'unexpected RAM jobs')
    registration = REGISTER.rstrip() + ' WidgetRenderer_Default\n' if extended_cache else REGISTER
    files = {input_bridge: sha(tree / input_bridge)}
    if trace_screenshot:
        log = 'lib/libace6-screenshot-log.dylib'
        build_screenshot_log(tmp, tree / log)
        registration += f'/hakios/{log} SpringBoard backboardd ScreenshotServicesService\n'
        files[log] = sha(tree / log)
    # The base may already contain a registration from the resident build.
    vt_path = '/hakios/' + VT_LIBRARY
    inherited = ''.join(line for line in conf.read_text().splitlines(keepends=True)
                        if line.split(maxsplit=1)[:1] != [vt_path])
    (tree / 'fw').mkdir(exist_ok=True)
    if vpu_firmware is not None:
        build_video_toolbox(tree / VT_LIBRARY)
        files[VT_LIBRARY] = sha(tree / VT_LIBRARY)
        registration = f'{vt_path} mediaserverd videocodecd com.apple.WebKit.GPU\n' + registration
        shutil.copyfile(vpu_firmware, tree / VPU_FIRMWARE)
        files[VPU_FIRMWARE] = sha(tree / VPU_FIRMWARE)
        require(files[VPU_FIRMWARE] == sha(vpu_firmware), 'Iris firmware copy mismatch')
    else:
        (tree / VT_LIBRARY).unlink(missing_ok=True)
        (tree / VPU_FIRMWARE).unlink(missing_ok=True)
    conf.write_text(registration + inherited)
    torch_digest = stage_torch_bridge(tree, torch)
    if torch_digest:
        files[TORCH_LIBRARY] = torch_digest
    files.update(stage_environment(tree, ssc_registry))
    for name in (*LIBS, 'lib/AnnibaleMetal.bundle/Info.plist'):
        dest = tree / name
        dest.parent.mkdir(exist_ok=True, parents=True)
        if shader_cache and name == LIBS[2]:
            build_shader_cache_registration(tmp, dest, extended_cache, presentation_perf, pipeline_cache)
        else:
            shutil.copy2(build / name, dest)
        files[name] = sha(dest)
    records = {item['name']: item['sha256'] for item in json.loads((FW / 'provenance.json').read_text())['records']}
    for suffix in ('gmu.bin', 'sqe.fw', 'aqe.fw', 'zap.mbn'):
        name = 'gen80000_' + suffix
        require(sha(FW / name) == records[name], name)
        shutil.copyfile(FW / name, tree / 'fw' / name)
        files['fw/' + name] = records[name]
    if wifi:
        stage_wifi_config(tree, tmp)
        directory, provenance = wifi
        for name, record in provenance['files'].items():
            shutil.copyfile(directory / name, tree / 'fw' / name)
            require(sha(tree / 'fw' / name) == record['sha256'], name)
    if wifi_test:
        stage_wifi_test(tree, wifi_test)
    ipa_files = ipa['stage'](tree, tmp) if ipa else None
    subprocess.run([sys.executable, P['APFS_TOOLS'] / 'mkapfs.py', '-z', '--plain', 'fw',
                    '-o', output, f'Hakios={tree}'], check=True)
    replay = tmp / 'readback'
    replay.mkdir()
    P['extract_auxiliary'](output, replay)
    for path in tree.rglob('*'):
        copy = replay / path.relative_to(tree)
        require(copy.stat().st_mode == path.stat().st_mode, path)
        if path.is_file():
            require(sha(path) == sha(copy), path)
    container = P['Container'](output)
    try:
        vol = P['pick_volume'](container, 'Hakios')
        for path in (tree / 'fw').iterdir():
            ino = vol.inode(vol.lookup('/fw/' + path.name)[0])
            require(ino.decmpfs is None, f'compressed firmware: {path.name}')
    finally:
        container.close()
    return files, sha(keyboard), check_libs(replay), ipa_files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path)
    parser.add_argument('--profile', action='store_true', help='K90 frame-split touch_lat timeline')
    parser.add_argument('--fast-touch', action='store_true', help='Qualify S3910 GPIO report timing at startup')
    parser.add_argument('--dpu', choices=('triple', 'scale', 'mix'),
                        help='Test three slots, dual-VIG scaling or NV12 + BGRA hardware mixing')
    parser.add_argument('--ramlog', action='store_true', help='PLQ110 reserved RAM exit log, requires rooted Android for retrieval')
    parser.add_argument('--trace-init', action='store_true', help='Allow time to read USB logs during GPU initialization')
    parser.add_argument('--speaker-firmware', type=Path, help='Local PLQ110 ADSP firmware tar or packed container')
    battery = parser.add_mutually_exclusive_group()
    battery.add_argument('--battery-telemetry', action='store_true',
                         help='Enable PLQ110 SN28Z729 hardware I2C and PMIC GLINK USB telemetry')
    battery.add_argument('--battery-gpio', action='store_true',
                         help='Use the PLQ110 GPIO gauge path for comparison')
    battery.add_argument('--battery-sdp-qualify', action='store_true',
                         help='Compare the PLQ110 SDP charge policy without programming the charger')
    battery.add_argument('--battery-sdp-policy', action='store_true',
                         help='Enable authenticated PLQ110 SDP charging with native protection votes')
    battery.add_argument('--battery-dcp-policy', action='store_true',
                         help='Enable PLQ110 SDP and 5 V DCP charging with stock AICL and protection votes')
    battery.add_argument('--battery-qc2-policy', action='store_true',
                         help='Qualify PLQ110 QC 2.0 at fixed 5 V and 9 V')
    battery.add_argument('--battery-qc3-compat', action='store_true',
                         help='Qualify PLQ110 QC 3.0 adapters with stock fixed 5 V and 9 V requests')
    battery.add_argument('--battery-ufcs-probe', action='store_true',
                         help='Read PLQ110 UFCS adapter capabilities with the stock charger ADSP')
    battery.add_argument('--battery-ufcs-auth', action='store_true',
                         help='Qualify stock PLQ110 UFCS authentication at 5 V with a local provider job')
    battery.add_argument('--battery-ufcs-initial-pdo', action='store_true',
                         help='Qualify the first authenticated PLQ110 UFCS 5 V / 800 mA request')
    battery.add_argument('--battery-ufcs-bypass-probe', action='store_true',
                         help='Qualify the PLQ110 UFCS BYPASS voltage ramp with the pump off')
    battery.add_argument('--battery-ufcs-pump-probe', action='store_true',
                         help='Qualify the PLQ110 UFCS pump at 800 mA for up to 12 seconds')
    battery.add_argument('--battery-ufcs-current-probe', action='store_true',
                         help='Qualify the PLQ110 UFCS loaded 11 V request and current steps up to 1.6 A')
    battery.add_argument('--battery-ufcs-impedance-probe', action='store_true',
                         help='Qualify the PLQ110 UFCS 4 A preliminary impedance hold for up to 12 seconds')
    parser.add_argument('--battery-usage', action='store_true',
                        help='Qualify the 23G90 PowerLog producer on an existing UFS System')
    parser.add_argument('--ssc-registry', type=Path,
                        help='Local PLQ110 SSC bundle (defaults to inputs/ace6-ssc.bin or the base bundle)')
    parser.add_argument('--wifi-firmware', type=Path, help='PLQ110 firmware and MAC collected by wifi/read-factory.py')
    parser.add_argument('--wifi-test', type=Path, help='JSON credentials for a one-boot WPA2 test network')
    video = parser.add_mutually_exclusive_group()
    video.add_argument('--vpu-firmware', type=Path,
                       help='Override ios26-work/inputs/vpu35_4v.mbn for Wi-Fi/UFS boots')
    video.add_argument('--no-iris', action='store_true', help='Omit Iris firmware and VT bridge for diagnostics')
    parser.add_argument('--return-after', type=int, default=180,
                        help='Timed return in seconds, or 0 for manual return')
    parser.add_argument('--ipa-installer', action='store_true', help='Stage K90 TrollStore on UFS Data boots')
    parser.add_argument('--trace-screenshot', action='store_true', help='Observe SpringBoard screenshot request and capture')
    storage = parser.add_mutually_exclusive_group()
    storage.add_argument('--ufs-scan', action='store_true', help='PLQ110 read-only UFS capacity and GPT scan with the RAM root')
    storage.add_argument('--ufs-read-test', action='store_true', help='Read both ends of each iOS partition under the RAM root')
    storage.add_argument('--ufs-root', action='store_true', help='Small Boot md0 and an existing read-only Darwin System on UFS')
    parser.add_argument('--ufs-data', type=Path, help='Deployment directory for the provisioned APFS Data partition')
    parser.add_argument('--ufs-nvram', action='store_true', help='Keep CHRP NVRAM in the provisioned darwin_nvram partition')
    parser.add_argument('--ufs-queue-mutex', action='store_true', help='Use XNU mutex handoff on the UFS runtime queue')
    performance = parser.add_mutually_exclusive_group()
    performance.add_argument('--joint-perf', action='store_true', help='Enable PLQ110 display priority, eight GPU submissions and UFS DMA batching')
    performance.add_argument('--joint-perf-extended', action='store_true',
                             help='Also enable display row tracking, backdrop caching, GPU floor 4 and 256 KiB UFS transfers')
    performance.add_argument('--joint-perf-interactive', action='store_true',
                             help='Use interaction-aware CPU placement, PLQ110 full redraw and UFS hybrid waits')
    performance.add_argument('--joint-perf-latency', action='store_true',
                             help='Enable PLQ110 adaptive touch, three display threads, shader caches and shorter UFS waits')
    performance.add_argument('--joint-perf-grouped-io', action='store_true',
                             help='Use UFS read grouping, a 3.5 GHz CPU cap, two display threads and expanded shader caching')
    performance.add_argument('--joint-perf-presentation', action='store_true',
                             help='Pair K90 SDR headroom and private stitched AIR caching with UFS completion interrupts')
    performance.add_argument('--joint-perf-delivery', action='store_true',
                             help='Enable private pipeline prewarm, paced frame capture and lower UFS timer overhead')
    performance.add_argument('--joint-perf-handoff', action='store_true',
                             help='Reduce display and UFS handoff latency, verify SCMI recovery and log pipeline replay')
    performance.add_argument('--joint-perf-final', action='store_true',
                             help='Use the PLQ110 handoff profile with GPU IFPC and verified UFS Auto-Hibern8')
    performance.add_argument('--joint-perf-full', action='store_true',
                             help='Exercise async UFS, PSCI deep idle and the K90 VM configuration together')
    parser.add_argument('--psci-idle', choices=('off', 'c4', 'cl5'),
                        help='Select idle depth for --joint-perf-full (default: cl5)')
    parser.add_argument('--ufs-serialized', action='store_true',
                        help='Use the serialized UFS data path with --joint-perf-full')
    parser.add_argument('--boot-dictionaries', action='store_true',
                        help='Supply missing 23G90 input dictionaries on a package-local Boot volume')
    parser.add_argument('--torch', action=argparse.BooleanOptionalAction,
                        help='Include the PLQ110 flashlight bridge (default: on with a compatible kernel)')
    parser.add_argument('--tap-script', type=Path,
                        help='Embed a scripted touch sequence in the auxiliary APFS image')
    parser.add_argument('--kernel-taps', action='store_true',
                        help='Run the tap script through the kernel touch device on UFS boots')
    parser.add_argument('--kernel', type=Path,
                        help='Use a specific compiled kernel instead of build/kernel/mach.development.bcm2837')
    parser.add_argument('--base', type=Path, default=RESIDENT / 'desktop-expanded-direct-metal-system-02')
    parser.add_argument('--stage1', type=Path, default=RESIDENT / 'desktop-expanded-a830-keyboard-01')
    parser.add_argument('--build', type=Path, default=Path('/root/ace6-direct26/k90'))
    parser.add_argument('--original', type=Path, default=Path('/root/hakios26-23g90/rootfs'))
    args = parser.parse_args()
    require(not args.ufs_data or args.ufs_root, '--ufs-data requires --ufs-root')
    require(not args.battery_usage or args.ufs_data, '--battery-usage requires the writable UFS Data volume')
    require(not args.ufs_nvram or args.ufs_data, '--ufs-nvram requires --ufs-data')
    require(not args.speaker_firmware or args.wifi_firmware, '--speaker-firmware requires the Wi-Fi SMMU startup profile')
    battery_qc = args.battery_qc2_policy or args.battery_qc3_compat
    battery_bypass = (args.battery_ufcs_bypass_probe or args.battery_ufcs_pump_probe or
                      args.battery_ufcs_current_probe or args.battery_ufcs_impedance_probe)
    battery_pdo = args.battery_ufcs_initial_pdo or battery_bypass
    battery_dcp = args.battery_dcp_policy or battery_qc or args.battery_ufcs_probe or args.battery_ufcs_auth or battery_pdo
    battery_policy = args.battery_sdp_policy or battery_dcp
    battery_geni = args.battery_telemetry or args.battery_sdp_qualify or battery_policy
    require(not battery_policy or args.ufs_root, 'PLQ110 charge policy requires the UFS System root')
    require(not (battery_geni or args.battery_gpio) or args.speaker_firmware,
            'PLQ110 battery telemetry requires the local ADSP firmware')
    require(not args.wifi_firmware or args.ufs_data, '--wifi-firmware requires the UFS Data volume')
    require(not args.wifi_test or args.wifi_firmware, '--wifi-test requires --wifi-firmware')
    require(0 <= args.return_after <= 2147483647, 'invalid --return-after seconds')
    require(not args.vpu_firmware or args.wifi_firmware, '--vpu-firmware requires the Wi-Fi SMMU startup profile')
    if args.wifi_firmware and not args.no_iris:
        args.vpu_firmware = args.vpu_firmware or P['WORK'] / 'inputs/vpu35_4v.mbn'
        require(args.vpu_firmware.is_file() and args.vpu_firmware.stat().st_size > 0,
                f'missing or empty Iris firmware: {args.vpu_firmware}')
    require(not args.ipa_installer or args.ufs_data, '--ipa-installer requires the UFS Data volume')
    ipa = runpy.run_path(str(BOARD / 'ipa/package.py')) if args.ipa_installer else None
    require(not args.ufs_queue_mutex or args.ufs_root, '--ufs-queue-mutex requires --ufs-root')
    require(not args.psci_idle or args.joint_perf_full, '--psci-idle requires --joint-perf-full')
    require(not args.ufs_serialized or args.joint_perf_full, '--ufs-serialized requires --joint-perf-full')
    psci_idle = args.psci_idle or 'cl5'
    final_perf = args.joint_perf_final or args.joint_perf_full
    handoff_perf = args.joint_perf_handoff or final_perf
    delivery_perf = args.joint_perf_delivery or handoff_perf
    presentation_perf = args.joint_perf_presentation or delivery_perf
    grouped_io = args.joint_perf_grouped_io or presentation_perf
    latency_perf = args.joint_perf_latency or grouped_io
    interactive_perf = args.joint_perf_interactive or latency_perf
    wide_perf = args.joint_perf_extended or interactive_perf
    joint_perf = args.joint_perf or wide_perf
    require(not joint_perf or args.ufs_root, 'joint performance profiles require --ufs-root')
    require(not interactive_perf or args.ufs_queue_mutex, 'interactive performance profiles require --ufs-queue-mutex')
    require(not latency_perf or args.ufs_data, '--joint-perf-latency requires --ufs-data')
    require(not args.boot_dictionaries or args.ufs_root, '--boot-dictionaries requires --ufs-root')
    require(not args.tap_script or args.profile, '--tap-script requires --profile')
    require(not args.kernel_taps or args.tap_script and args.ufs_root, '--kernel-taps requires --tap-script and --ufs-root')
    # Preserve a workspace junction in the relative path consumed by Windows.
    base, out = args.base.absolute(), args.out.resolve()
    require(not out.exists(), f'refusing to overwrite {out}')
    sources = {
        name: subprocess.check_output(['git', '-C', PROJECT / name, 'rev-parse', 'HEAD'], text=True).strip()
        for name in ('hackios-xnu-kernel', 'hackios-xnu-userland', 'TrollStore')
    }
    reflection = 'air_metal_reflection.h'
    abi = sha(USERLAND / 'metal' / reflection)
    require(abi == sha(args.build / 'mesa-26.2.5/src/compiler/air' / reflection), 'AIR reflection ABI mismatch')
    if presentation_perf:
        for name in (LIBS[1], METAL):
            require(b'ACE6_STITCHED_AIR_CACHE_DIR' in (args.build / name).read_bytes(),
                    f'{name} requires ACE6_PRIVATE_AIR_CACHE=1 build-metal.sh')
    if delivery_perf:
        for name in (LIBS[1], METAL):
            require(b'ACE6_PIPELINE_CACHE_DIR' in (args.build / name).read_bytes(),
                    f'{name} requires ACE6_PRIVATE_PIPELINE_CACHE=1 build-metal.sh')
    system = base / 'system-23g90.apfs'
    root = base / 'boot-23g90.apfs' if args.ufs_root else system
    size = root.stat().st_size
    require(0 < size <= 0x138000000 and size % 16384 == 0, 'invalid RAM window')
    hashes = {n: h for h, n in (line.split() for line in (base / 'SHA256SUMS').read_text().splitlines())}
    for path in dict.fromkeys((base / 'auxiliary.apfs', base / 'identity.bin', root, system)):
        require(sha(path) == hashes[path.name], path)
    models, shaders = check_root(system, args.original, full=args.ufs_root)
    resource_manifest = None
    if args.ufs_root:
        check_boot(root, system)
        with system.open('rb') as fp:
            header = fp.read(4096)
        magic, block_size, blocks = struct.unpack_from('<4sIQ', header, 32)
        require(magic == b'NXSB' and block_size == 4096 and blocks * block_size == system.stat().st_size,
                'System must be a single complete APFS container')
        header_crc = zlib.crc32(header)
        audit_path = base / 'resource-audit.json'
        if audit_path.is_file():
            audit = json.loads(audit_path.read_text())
            resource_manifest = audit['new_resource_manifest_sha256']
            require(audit['build'] == '23G90' and not audit['problems'] and resource_manifest
                    and audit['system_sha256'] == hashes[system.name] and audit['system_bytes'] == blocks * block_size,
                    'System does not match its resource audit')
    kernel = args.kernel or args.build / 'kernel/mach.development.bcm2837'
    raw = kernel.read_bytes()
    for marker in (b'AnnibaleMetalDevice', b'AnnibaleGPU registered with A830 BOs', b'oem stop',
                   b'ace6_direct_capture', b'ace6_sched', b'direct: cores at', b'direct: cpu %u at'):
        require(marker in raw, f'missing {marker}')
    if args.vpu_firmware:
        for marker in (b'/dev/annibale-iris', b'vpu35_4v.mbn',
                       b'SM8750 Iris VPU v3.5 online'):
            require(marker in raw, f'kernel lacks Iris marker {marker!r}')
    segments, entry, chains, pac, dyld = P['inspect_macho'](raw)
    require(pac and not dyld and chains and min(s[0] for s in segments) == 0xfffffff007004000,
            'bad arm64e kernel')
    fixups = P['kernel_fixups'](chains, segments)
    require(fixups == 5, 'unexpected common fixups')
    # Use the same RAMFS and compressor budget as the v126 desktop, with no legacy GPU switches.
    cmd = ('rd=md0 cpus=8 ufs=0 buttons=1 touchscreen=1 gpu=0 launchd_unsecure_cache=1 '
           'cpufreq=1 cpufreq_mhz=3100 ace6_sched=1 '
           f'loader_return_after={args.return_after} caenv=CA_DISABLE_BACKDROP_CACHE=1 '
           'caenv=CA_DISABLE_FILTER_MERGING=1 caenv=CA_DISABLE_TILE_SHADERS=1 '
           'caenv=CA_DISABLE_INLINE_SDFS=1 '
           'vm_compression_limit=131072 kern.compressor_pool_multiplier=6 ' + GPU_ARGS)
    if ipa:
        require(b'ipa-result' in raw and b'oem hold-return' in raw, 'kernel lacks the USB IPA inbox')
        cmd = cmd.replace(' ace6_usb=1 ', ' ace6_usb=2 ')
    if not args.kernel_taps and not args.wifi_firmware:
        cmd += ' taps=1'
    if args.ufs_scan or args.ufs_root or args.ufs_read_test:
        require(b'ace6_ufs_ro' in raw and b'ace6-ufs: GPT' in raw, 'missing PLQ110 UFS scan')
        if args.ufs_read_test:
            require(b'ace6-ufs: partition read test' in raw, 'missing partition read test')
            cmd += ' ace6_ufs_ro=3'
            ufs_mode = 'read-test'
        elif args.ufs_root:
            require(b'ace6_nx_crc' in raw, 'kernel lacks UFS System header verification')
            cmd += f' ace6_ufs_ro=2 root_apfs=ufs_darwin ace6_nx_crc=0x{header_crc:08x}'
            ufs_mode = 'root-ro'
        else:
            cmd += ' ace6_ufs_ro=1'
            ufs_mode = 'scan'
    if args.ufs_data:
        require(b'ace6_data' in raw and b'apfs-rw:' in raw, 'kernel lacks APFS Data support')
        identity_args = data_identity(args.ufs_data, hashes[system.name])
        cmd += (' ace6_data=1 ace6_var_id=0x{data_uuid_crc32} ace6_gpt=0x{gpt_crc32}'
                ' ace6_var_lba={data_start} ace6_var_n={data_blocks} var_apfs=1').format(**identity_args)
    if args.ufs_nvram:
        require(b'ace6-nvram: controller registered' in raw, 'kernel lacks UFS NVRAM support')
        cmd += ' ace6_nvram=1'
    if args.ufs_queue_mutex:
        require(b'ace6_ufs_mutex' in raw, 'kernel lacks the UFS queue mutex')
        cmd += ' ace6_ufs_mutex=1'
    if joint_perf:
        for marker in (b'fb_pri', b'adreno8_inflight', b'ace6_ufs_dma_batch'):
            require(marker in raw, f'kernel lacks {marker}')
        cmd = cmd.replace(' adreno8_inflight=4 ', ' adreno8_inflight=8 ')
        cmd += ' fb_pri=92'
        if wide_perf:
            for marker in (b'fb_rows', b'adreno8_floor', b'ace6-ufs: transfer max_kib='):
                require(marker in raw, f'kernel lacks {marker}')
            cmd = cmd.replace(' caenv=CA_DISABLE_BACKDROP_CACHE=1 ', ' ')
            cmd += ' ace6_ufs_dma_batch=2 adreno8_floor=4'
        else:
            cmd += ' ace6_ufs_dma_batch=1'
        if args.joint_perf_extended:
            cmd = cmd.replace(' fb_rows=0 ', ' fb_rows=1 ')
        if interactive_perf:
            for marker in (b'interactive cluster placement enabled', b'ace6_ufs_sleep'):
                require(marker in raw, f'kernel lacks {marker}')
            cmd = cmd.replace(' ace6_sched=1 ', ' ace6_sched=2 ')
            for name in ('FILTER_MERGING', 'INLINE_SDFS'):
                cmd = cmd.replace(f' caenv=CA_DISABLE_{name}=1 ', ' ')
            cmd += ' ace6_ufs_sleep=1'
        if latency_perf:
            for marker in (b'per-cluster placement enabled', b'adaptive 2/8 ms polling enabled', b'fb_src_tl'):
                require(marker in raw, f'kernel lacks {marker}')
            cmd = cmd.replace(' ace6_sched=2 ', ' ace6_sched=3 ')
            if grouped_io:
                require(b'metadata cluster=' in raw, 'kernel lacks APFS UFS read grouping')
                require(b'oem ufs-log-received' in raw, 'kernel lacks UFS exit log acknowledgement')
                cmd = cmd.replace(' cpufreq_mhz=3100 ', ' cpufreq_mhz=3500 ')
                cmd += ' ace6_perf=2'
                if presentation_perf:
                    require(b'completion IRQ %u enabled=' in raw, 'kernel lacks UFS completion interrupts')
                    cmd += f' ace6_ufs_irq={3 if args.joint_perf_handoff else 2 if delivery_perf else 1}'
                if delivery_perf:
                    require(b'ace6_fb_delivery' in raw and b'completion IRQ fallback_us=' in raw,
                            'kernel lacks frame delivery or UFS fallback tuning')
                    cmd += f' ace6_fb_delivery={2 if handoff_perf else 1}'
                if handoff_perf:
                    require(b'ace6_cpu_restore_retry' in raw and b'completion IRQ first_check_us=250' in raw,
                            'kernel lacks the SCMI retry or UFS first completion check')
                    for library in (LIBS[1], METAL):
                        require(b'ace6-prewarm:' in (args.build / library).read_bytes(),
                                f'{library} lacks USB replay statistics')
                    cmd += ' ace6_cpu_restore_retry=1'
                if final_perf:
                    require(b'ace6_ufs_ahit' in raw and b'adreno8_ifpc' in raw,
                            'kernel lacks UFS Auto-Hibern8 or Adreno IFPC')
                    cmd += ' ace6_ufs_ahit=1 adreno8_ifpc=1'
                if args.joint_perf_full:
                    for marker in (b'ace6-ufs: async slots=', b'ace6-perf: early vnode target=', b'ace6-psci: C4='):
                        require(marker in raw, f'kernel lacks {marker}')
                    # Leave space for the loader's own boot arguments.
                    cmd = cmd.replace(' adreno8_fine=0 ', ' ')
                    if args.ufs_serialized:
                        cmd += {'off': '', 'c4': ' psci_idle=1', 'cl5': ' psci_idle=1 psci_cl5=1'}[psci_idle]
                    else:
                        cmd += ' ace6_full=1'
                        cmd += {'off': ' psci_idle=0', 'c4': ' psci_cl5=0', 'cl5': ''}[psci_idle]
                    cmd += ' fb_idle_probe=3'
            else:
                cmd = cmd.replace(' fb_threads=2 ', ' fb_threads=3 ')
                cmd += ' ace6_perf=1 fb_src_tl=1'
    if args.boot_dictionaries:
        cmd += ' ace6_dictionaries=1'
    if args.profile:
        cmd += ' gpu_log=1 touch_lat=1'
    if args.ramlog:
        require(b'ace6_ramlog' in raw, 'missing PLQ110 RAM diagnostic overlay')
        cmd += ' ace6_ramlog=1'
    if args.trace_init:
        require(b'ace6_gpu_trace' in raw, 'missing init trace overlay')
        cmd += ' ace6_gpu_trace=1'
    wifi = None
    if args.wifi_firmware:
        for marker in (b'ace6_wifi', b'AnnibaleWLAN', b'ace6-wifi: PERST asserted'):
            require(marker in raw, f'kernel lacks {marker}')
        wifi, mac = wifi_firmware(args.wifi_firmware, b'WLFW QDSS config accepted' in raw)
        if args.wifi_test:
            require(b'CoreWiFi owns the RAM-only test association' in raw, 'kernel lacks the RAM-only Wi-Fi test hook')
            if json.loads(args.wifi_test.read_text()).get('scan_frequency') is not None:
                require(b'ace6-wifi-scan.bin' in raw, 'kernel lacks the RAM-only channel hint')
        # The Wi-Fi kernel carries the desktop pause, watch and idle-probe defaults.
        for default in ('adreno8_pause=0', 'adreno8_watch=0', 'adreno8_return=0', 'sample=0', 'fb_idle_probe=3'):
            cmd = cmd.replace(' ' + default, '')
        cmd += f' ace6_wifi=1 wifi_mac={mac}'
        if wifi['bdf'] != 'bdwlan.elf':
            cmd += ' pcie_bdf=' + wifi['bdf']
    if args.speaker_firmware:
        require(b'ace6-speaker: ADSP and GPR ready' in raw, 'kernel lacks the PLQ110 AudioReach speaker path')
        cmd += ' speaker=1'
    if battery_geni or args.battery_gpio:
        require(b'ace6-sn28: sample=' in raw and b'PMIC_RTR_ADSP_APPS' in raw, 'kernel lacks PLQ110 telemetry')
        if battery_geni:
            require(b'ace6-sn28: GENI hub S1 controller ready' in raw, 'kernel lacks the PLQ110 GENI path')
        mode = 2 if args.battery_gpio else 3
        if args.battery_sdp_qualify or battery_policy:
            require(b'ace6-battery: SDP qualification' in raw, 'kernel lacks PLQ110 SDP qualification')
            require(b'ace6-usbtemp: PMK8550 SDAM0' in raw, 'kernel lacks PLQ110 connector ADC')
            mode = 6
        if battery_policy:
            require(b'ace6-ufs: PLQ110 charge CV record' in raw and b'ace6-sn28: AP pack authentication' in raw,
                    'kernel lacks PLQ110 CV record or pack authentication')
            mode = 7
        if battery_dcp:
            require(b'ace6-battery: DCP AICL' in raw, 'kernel lacks PLQ110 DCP AICL')
            mode = 8
        if battery_qc:
            require(b'ace6-battery: QC2 VBUS' in raw, 'kernel lacks the PLQ110 QC 2.0 worker')
            mode = 9
        if args.battery_qc3_compat:
            require(b'ace6-battery: QC3 fixed-voltage qualification' in raw,
                    'kernel lacks PLQ110 QC 3.0 fixed-voltage support')
            mode = 10
        if args.battery_ufcs_probe:
            require(b'ace6-battery: UFCS capability qualification' in raw, 'kernel lacks the PLQ110 UFCS probe')
            mode = 11
        if args.battery_ufcs_auth or battery_pdo:
            require(b'ace6-battery: UFCS 5V authorization endpoint ready' in raw,
                    'kernel lacks the PLQ110 UFCS provider bridge')
            mode = 12
        if battery_pdo:
            require(b'ace6-battery: UFCS initial PDO qualification' in raw,
                    'kernel lacks the PLQ110 initial UFCS PDO profile')
            mode = 13
        if battery_bypass:
            require(b'ace6-battery: UFCS BYPASS voltage qualification' in raw,
                    'kernel lacks the PLQ110 UFCS BYPASS voltage probe')
            mode = 14
        if args.battery_ufcs_pump_probe:
            require(b'ace6-battery: UFCS 800 mA physical pump qualification' in raw,
                    'kernel lacks the PLQ110 UFCS pump probe')
            mode = 15
        if args.battery_ufcs_current_probe:
            require(b'ace6-battery: UFCS loaded current qualification' in raw,
                    'kernel lacks the PLQ110 UFCS loaded current probe')
            mode = 16
        if args.battery_ufcs_impedance_probe:
            require(b'ace6-battery: UFCS preliminary impedance qualification' in raw,
                    'kernel lacks the PLQ110 UFCS preliminary impedance probe')
            mode = 17
        cmd += f' ace6_battmgr={mode}'
    cmd = dpu_arguments(cmd, args.dpu, raw)
    cmd = touch_arguments(cmd, args.fast_touch, raw)
    has_torch = b'ace6-torch: /dev/hakios-torch ready' in raw
    torch = has_torch if args.torch is None else args.torch
    if torch:
        require(has_torch, 'kernel lacks the PLQ110 flashlight driver')
        cmd += ' torch=3'
    if args.battery_usage:
        cmd = battery_usage_boot_args(cmd, raw)
    limit = 1023 - len('debug=0x8 ') if args.joint_perf_full else 1022
    if wifi:
        limit = 1023 - len('debug=0x8 serial=3 lowdma=0xffffffff lowdma_mb=128 hakios_bar_y=2800 ')
    require(len(cmd.encode()) <= limit, 'boot arguments exceed init buffer')
    registry = args.ssc_registry
    default_registry = P['WORK'] / 'inputs/ace6-ssc.bin'
    if registry is None and args.ufs_root and default_registry.is_file():
        registry = default_registry
    stage = 'ace6-stage1-ramboot'
    info = json.loads((args.stage1 / (stage + '.json')).read_text())
    require(info['purpose'] == 'usb-ram-root' and info['image_sha256'] == sha(args.stage1 / (stage + '.img')),
            'wrong USB stage1')
    with tempfile.TemporaryDirectory(dir=out.parent) as staging, tempfile.TemporaryDirectory() as scratch:
        target = Path(staging)
        speaker_firmware = None
        if args.speaker_firmware:
            speaker_firmware = Path(scratch) / 'ace6-adsp.bin'
            speaker_digest = stage_speaker_firmware(args.speaker_firmware, speaker_firmware)
        if args.boot_dictionaries or speaker_firmware:
            local_boot = target / root.name
            size = rebuild_boot(root, system, args.original, Path(scratch), local_boot,
                                args.boot_dictionaries, speaker_firmware)
            hashes[root.name] = sha(local_boot)
            root = out / local_boot.name
        image = target / 'auxiliary.apfs'
        graphics, keyboard, symbols, ipa_files = auxiliary(base, args.build, image, Path(scratch),
                                                args.ufs_root, args.tap_script, args.kernel_taps,
                                                latency_perf, grouped_io, presentation_perf, delivery_perf,
                                                args.joint_perf_full,
                                                (args.wifi_firmware, wifi) if wifi else None, args.original,
                                                args.wifi_test, ipa, args.trace_screenshot, args.vpu_firmware, torch,
                                                registry, args.battery_usage)
        if AMBIENT_LIBRARY in graphics:
            require(b'TCS3720 HID registry binding' in raw, 'kernel lacks the PLQ110 environment driver')
        for ext in ('.img', '.json'):
            shutil.copy2(args.stage1 / (stage + ext), target)
        identity = target / 'identity.bin'
        shutil.copyfile(base / identity.name, identity)
        payload = target / 'ace6-23g90.xnup'
        subprocess.run([sys.executable, P['COMMON'] / 'arch/arm64/boot/mkpayload.py', '-o', payload,
                        '--cmdline', cmd, '--rdres', f'{size:x}', f'kernel={kernel}', f'ramdisk={image}',
                        f'identity={identity}'], check=True)
        data = payload.read_bytes()
        require(len(data) <= 60 << 20, 'runtime USB DMA pool overlap')
        entries = P['payload_entries'](data)
        require(entries == dict(kernel=raw, ramdisk=image.read_bytes(), identity=identity.read_bytes(),
                                cmdline=cmd.encode() + b'\0', rdres=f'{size:x}'.encode() + b'\0'), 'XNUP readback')
        metadata = dict(payload_bytes=len(data), payload_sha256=sha(payload), boot_args=cmd,
                        entry_bytes={k: len(v) for k, v in entries.items()},
                        entry_sha256={k: P['digest'](v) for k, v in entries.items()},
                        kernel_entry=hex(entry), kernel_fixup_segments=fixups, resident_root=os.path.relpath(root, out),
                        resident_root_bytes=size, resident_root_sha256=hashes[root.name], graphics_sha256=graphics,
                        graphics_source=sources, graphics_backend='direct-metal', air_imports=symbols,
                        reflection_header_sha256=abi,
                        spotlight_sha256=models, system_metallib_sha256=shaders,
                        keyboard_preferences_sha256=keyboard, hardware_tested=False)
        if wifi:
            metadata['wifi_firmware'] = wifi
            if args.wifi_test:
                metadata['wifi_test'] = 'ram-only-wpa2'
            metadata['boot_args'] = cmd.replace(mac, '<factory Wi-Fi address>')
        if args.speaker_firmware:
            metadata['speaker_firmware_sha256'] = speaker_digest
        if AMBIENT_LIBRARY in graphics:
            metadata['environment'] = {'ssc_registry_sha256': graphics[SSC_REGISTRY],
                                       'ambient_brightness_sha256': graphics[AMBIENT_LIBRARY]}
        if args.vpu_firmware:
            metadata['vpu_firmware_sha256'] = graphics[VPU_FIRMWARE]
            metadata['video_toolbox'] = 'annibale-iris-v3.5'
        if ipa_files:
            metadata['trollstore'] = ipa_files
        if args.tap_script is not None:
            metadata['tap_script_sha256'] = sha(args.tap_script)
            metadata['tap_input_path'] = 'kernel-touch' if args.kernel_taps else 'direct-hid'
            if args.kernel_taps and args.joint_perf_full:
                metadata['qualification_probe_sha256'] = sha(HERE / 'PerformanceQualification.c')
        if args.ufs_scan or args.ufs_root or args.ufs_read_test:
            metadata.update(ufs_mode=ufs_mode,
                            system_bytes=system.stat().st_size, system_sha256=hashes[system.name])
        if args.ufs_root:
            metadata['system_header_crc32'] = f'{header_crc:08x}'
            if resource_manifest:
                metadata['system_resource_manifest_sha256'] = resource_manifest
        if args.ufs_data:
            metadata.update(identity_args)
        if args.ufs_nvram:
            metadata['nvram_mode'] = 'ufs-chrp'
        if args.ufs_queue_mutex:
            metadata['ufs_queue'] = 'xnu-mutex'
        if joint_perf:
            metadata['joint_performance'] = dict(display_thread_priority=92, gpu_inflight_limit=8,
                                                 ufs_dma_batch=True)
            if wide_perf:
                metadata['joint_performance'].update(display_dirty_rows=args.joint_perf_extended,
                    gpu_floor_level=4, backdrop_cache=True, ufs_max_transfer_bytes=256 << 10)
            if interactive_perf:
                metadata['joint_performance'].update(cpu_placement='interactive',
                    ca_filter_merging_default=True, ca_inline_sdfs_default=True, ufs_spin_before_sleep_us=250)
            if latency_perf:
                metadata['joint_performance'].update(cpu_placement='per-cluster-interactive', display_threads=3,
                    touch_poll_us=[2000, 8000], ufs_completion_poll_us=250,
                    shader_cache=['nir', 'ir3'], display_source_timeline=True)
            if grouped_io:
                metadata['joint_performance'].update(display_threads=2, display_source_timeline=False,
                    cpu_request_cap_mhz=3500, apfs_ufs_metadata_blocks=8, apfs_group_ufs_reads=True,
                    shader_cache_extra_uid=276, shader_cache_extra_process='WidgetRenderer_Default',
                    ufs_exit_log_ack=True)
            if presentation_perf:
                metadata['joint_performance'].update(ufs_completion_irq=297,
                    ufs_irq_fallback_poll_us=1000 if delivery_perf else 250, edr_min_scaling_factor=1.0,
                    shader_cache=['nir', 'ir3', 'stitched-air'])
            if delivery_perf:
                metadata['joint_performance'].update(display_pending_poll_ms=8,
                    display_capture_interval_ms=100, private_pipeline_cache=True)
            if handoff_perf:
                metadata['joint_performance'].update(display_pending_poll_ms=4, display_capture_after_swap_release=True,
                    ufs_irq_first_check_us=250 if args.joint_perf_handoff else 1000,
                    cpu_restore_get_retries=1, pipeline_replay_usb_statistics=True)
            if final_perf:
                metadata['joint_performance'].update(gpu_ifpc_requested=True, ufs_auto_hibern8_requested_ms=50)
            if args.joint_perf_full:
                metadata['joint_performance'].update(ufs_async_requested_slots=0 if args.ufs_serialized else 4,
                    psci_idle_requested=psci_idle != 'off', psci_cl5_requested=psci_idle == 'cl5',
                    display_idle_probe=3, zone_va_bytes=16 << 30, compressor_boot_limit_bytes=2 << 30)
        payload.with_suffix('.xnup.json').write_text(json.dumps(metadata, indent=2) + '\n')
        sums = ''.join(f'{sha(f)}  {f.name}\n' for f in sorted(target.iterdir()))
        (target / 'SHA256SUMS').write_text(sums)
        target.rename(out)
        print('Direct Metal', len(data), metadata['payload_sha256'], 'AIR imports', symbols, 'models', len(models))


if __name__ == '__main__':
    main()
