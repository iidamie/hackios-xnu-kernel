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
import tempfile
import zlib

from sources import check_sources

HERE = Path(__file__).resolve().parent
BOARD = HERE.parents[1]
P = runpy.run_path(str(HERE.parent / 'package-turnip-ios26.py'))
RESIDENT = P['WORK'] / 'ace6-23g90-resident'
FW = HERE.parents[4] / 'device-info/gpu-android-v1/firmware'
METAL = 'lib/AnnibaleMetal.bundle/AnnibaleMetal'
LIBS = ('lib/libannibaleair.dylib', 'lib/libannibalemetal.dylib',
        'lib/libannibale-sbmetal-experiment.dylib', METAL)
FUNCTION_REFLECTION = {b'rwa_function_get_reflection', b'rwa_function_reflection_destroy'}
REGISTER = '/hakios/' + LIBS[2] + ' SpringBoard backboardd iconservicesagent MercuryPosterExtension\n'
GPU_ARGS = ('ace6_usb=1 adreno8=23 adreno8_pause=0 adreno8_fine=0 adreno8_watch=0 '
            'adreno8_keep=1 adreno8_return=0 adreno8_speed=14 adreno8_secure_preflight=4 '
            'adreno8_inflight=4 gpu_coherent=1 metal=1 metal_native=1 '
            'fb_dcs=0 fb_flip=2 fb_rows=0 fb_beat=0 fb_threads=2 fb_hz=120 fb_ca_hz=120 '
            'fbwidth=1272 fbheight=2800 fbpitch=455 dl_max=1 sample=0 ace6_direct_capture=1')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    with path.open('rb') as fp:
        return hashlib.file_digest(fp, 'sha256').hexdigest()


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


def dictionary_boot(root, system, original, tmp, output):
    # system-02 predates the UFS dictionary set. Carry it on the read-only
    # Boot volume until the next System deployment, outside the XNUP buffer.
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
    resident['stage_dictionaries'](original, tree / 'LinguisticData')
    subprocess.run([sys.executable, P['APFS_TOOLS'] / 'mkapfs.py', '-z', '-o', output,
                    f'Boot={tree}'], env={**os.environ, 'APFS_WORKERS': '4'}, check=True)
    size = (output.stat().st_size + 16383) & ~16383
    require(size <= 0x138000000, 'Boot with dictionaries exceeds the RAM window')
    os.truncate(output, size)
    check_boot(output, system)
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


def stage_job_cache(system, tree, tap_args=None, wifi_jobs=None, wifi_test=False, ipa=None):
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
                if wifi_jobs is not None:
                    labels = {job.get('Label') for job in jobs.values()}
                    for label in ('com.apple.wifid', 'com.apple.wifip2pd', 'com.apple.configd'):
                        if label in labels:
                            continue
                        job_path = f'System/Library/LaunchDaemons/{label}.plist'
                        job = plistlib.loads((wifi_jobs / job_path).read_bytes())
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
                if wifi_jobs is not None:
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
    # Native Cryptexes live on System. Only the combined-volume branch needs
    # a different outgoing mount point. Keep common's source tree intact.
    common = P['COMMON']
    mini = common / 'lib/libmini'
    init = tmp / 'init.c'
    shutil.copyfile(common / 'init/init.c', init)
    for name in ('native-preboot.patch', 'native-data.patch'):
        subprocess.run(['patch', '--batch', '--fuzz=0', init, '-i', BOARD / 'ufs' / name], check=True)
    if full_perf:
        text = init.read_text()
        marker = '\tif (sysctlbyname("kern.maxvnodes", NULL, NULL, &vnodes, sizeof(vnodes)) == 0) {'
        require(text.count(marker) == 1, 'common vnode configuration changed')
        init.write_text(text.replace(marker, '''\tint current = 0;
\tsize_t current_len = sizeof(current);
\tif (sysctlbyname("kern.maxvnodes", &current, &current_len, NULL, 0) == 0 && current >= vnodes) {
\t\tprintf("init: kernel vnode target %d\\n", current);
\t\treturn;
\t}
''' + marker))
    if shader_cache:
        text = init.read_text()
        header = '#include "mini.h"\n'
        mounted = '\t\t\tprintf("ace6-ufs: Data mounted reused=%d marker=1\\n", reused);\n'
        require(text.count(header) == text.count(mounted) == 1, 'Data restore entry point changed')
        cache = '\t\t\tace6_prepare_shader_cache();\n'
        if presentation_perf:
            # K90 G42 adds this preference only when the volume has no existing copy.
            edr = '/private/var/preferences/com.apple.libEDR.plist'
            preference = plistlib.dumps({'MinEDRScalingFactorLimit': 1.0}, fmt=plistlib.FMT_BINARY)
            values = ', '.join(str(byte) for byte in preference)
            cache += (f'\t\t\tint edr_fd = open("{edr}", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);\n'
                      '\t\t\tif (edr_fd >= 0) {\n'
                      f'\t\t\t\tstatic const unsigned char prefer_sdr[] = {{ {values} }};\n'
                      '\t\t\t\tint seeded = write(edr_fd, prefer_sdr, sizeof(prefer_sdr)) == sizeof(prefer_sdr);\n'
                      '\t\t\t\tclose(edr_fd);\n'
                      f'\t\t\t\tif (!seeded) unlink("{edr}");\n'
                      '\t\t\t\tprintf("ace6-display: seeded SDR headroom preference=%d\\n", seeded);\n'
                      '\t\t\t}\n')
        init.write_text(text.replace(header, header + '#include "ShaderCacheInit.inc"\n').replace(
            mounted, mounted + cache))
    if wifi:
        # K90's InterfaceNamer policy makes configd provision the new interface.
        text = init.read_text()
        mounted = '\t\t\tprintf("ace6-ufs: Data mounted reused=%d marker=1\\n", reused);\n'
        require(text.count(mounted) == 1, 'Data restore entry point changed')
        directory = '/private/var/preferences/SystemConfiguration'
        policy = directory + '/com.apple.InterfaceNamer.control.plist'
        contents = ', '.join(map(str, plistlib.dumps({'ConfigureNewInterfaces': True}, fmt=plistlib.FMT_BINARY)))
        init.write_text(text.replace(mounted, mounted + f'''\t\t\tmkdir("{directory}", 0755);
\t\t\tint wifi_fd = open("{policy}", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
\t\t\tif (wifi_fd >= 0) {{
\t\t\t\tstatic const unsigned char wifi_policy[] = {{ {contents} }};
\t\t\t\tint stored = write(wifi_fd, wifi_policy, sizeof(wifi_policy)) == sizeof(wifi_policy);
\t\t\t\tclose(wifi_fd);
\t\t\t\tif (!stored) unlink("{policy}");
\t\t\t\tprintf("ace6-wifi: InterfaceNamer policy seeded=%d\\n", stored);
\t\t\t}}
'''))
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('ROOT_LD', '/opt/unixnu-linux/CommandLineTools/usr/bin/ld')
    objects = []
    for source in (init, mini / 'mini.c', mini / 'start.S'):
        obj = tmp / (source.stem + '.o')
        subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
                        '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-I', mini,
                        *(['-DACE6_EXTENDED_SHADER_CACHE'] if extended_cache else []),
                        '-I', common / 'init', '-I', HERE, '-c', source, '-o', obj], check=True)
        objects.append(obj)
    subprocess.run([ld, '-static', '-arch', 'arm64e', '-platform_version', 'ios', '26.5', '26.5',
                    '-e', '_start', '-adhoc_codesign', '-no_fixup_chains', '-pagezero_size',
                    '0x100000000', '-o', dest, *objects], check=True)


def build_input_bridge(tmp, dest, script_timeline, trace_screenshot):
    source = P['COMMON'] / 'userland/userland/src'
    inject = tmp / 'inject26.c'
    shutil.copyfile(source / inject.name, inject)
    if script_timeline:
        subprocess.run(['patch', '--batch', '--fuzz=0', inject, '-i',
                        HERE / 'script-touch-timeline.patch'], check=True)
    text = inject.read_text()
    screenshot = '#include "ScreenshotSurface.inc"\n'
    setup = '\t\tspringboard_fixes();\n\t\tace6_install_screenshot();'
    if trace_screenshot:
        screenshot += '#include "ScreenshotTrace.inc"\n'
        setup += '\n\t\tace6_trace_screenshot();'
    substitutions = {
        'extern uint32_t IOSurfaceGetID(void *surface);': '#include <IOSurface/IOSurfaceRef.h>',
        '__attribute__((constructor))\nstatic void\nhakios26_init':
            screenshot + '\n__attribute__((constructor))\nstatic void\nhakios26_init',
        '\t\tspringboard_fixes();': setup,
        '#define HID_USAGE_VOLUME_UP': '#include "ScreenshotChord.h"\n\n'
                                      '#define HID_USAGE_SNAPSHOT              0x65\n'
                                      '#define HID_USAGE_VOLUME_UP',
        'HID_USAGE_VOLUME_DOWN : 0;': 'HID_USAGE_VOLUME_DOWN : t->finger == ACE6_BUTTON_SNAPSHOT ? HID_USAGE_SNAPSHOT : 0;',
        '\tIOHIDVirtualServiceClientDispatchEvent(buttons, event);':
            '\tBoolean sent = IOHIDVirtualServiceClientDispatchEvent(buttons, event);\n'
            '\tif (usage == HID_USAGE_SNAPSHOT && t->type == HAKIOS_BUTTON_UP) {\n'
            '\t\tsay("hakios: input: screenshot HID release %s\\n", sent ? "dispatched" : "failed");\n'
            '\t}',
    }
    for old, new in substitutions.items():
        require(text.count(old) == 1, f'input bridge marker changed: {old}')
        text = text.replace(old, new)
    inject.write_text(text)
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    swaps = ('SwapBegin', 'SwapEnd', 'SwapSetLayer', 'SwapSetEventWait', 'SwapSetEventSignal')
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os', '-fblocks',
                    '-dynamiclib', f'-fuse-ld={ld}', '-Wl,-adhoc_codesign', '-I', source, '-I', BOARD / 'input', '-I', HERE,
                    '-framework', 'CoreFoundation', '-framework', 'IOKit', '-framework', 'IOSurface',
                    '-lobjc', '-install_name', '/hakios/lib/libhakios26.dylib',
                    *(f'-Wl,-U,_IOMobileFramebuffer{name}' for name in swaps), inject, '-o', dest], check=True)


def build_screenshot_log(tmp, dest):
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    upstream = HERE.parents[4] / 'references/k90-userland/userland/src/inject/oslogwatch.c'
    source = tmp / 'screenshot-oslog.c'
    log_source = upstream.read_text()
    sink = '\t(void)sysctlbyname("kern.annibale.say", NULL, NULL, (void *)text, strlen(text) + 1);'
    require(log_source.count(sink) == 1, 'K90 log forwarding entry point changed')
    source.write_text(log_source.replace('#include <os/log.h>', '#include <os/log.h>\n#include <fcntl.h>\n#include <unistd.h>')
                      .replace(sink, '\tint console = open("/dev/console", O_WRONLY | O_NOCTTY);\n'
                                     '\tif (console >= 0) {\n'
                                     '\t\tdprintf(console, "ace6-screenshot: %s: %s\\n", getprogname(), text);\n'
                                     '\t\tclose(console);\n\t}') +
                      '\n#include "ScreenshotDisplayTrace.inc"\n')
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os', '-fblocks',
                    '-dynamiclib', f'-fuse-ld={ld}', '-Wl,-adhoc_codesign',
                    '-DOSLOG_MASK_PRIVATE', '-DOSLOG_LINES=256',
                    '-DOSLOG_MATCH=":Snapshotting]|:Capture]|:Screenshot]|Snapshot button triggering|screen capture|ScreenCapture|Render server|RenderDisplay|display snapshot|render_display|CASRender|CARenderServer|[com.apple.QuartzCore:|[com.apple.CoreAnimation:"',
                    '-I', HERE, '-framework', 'CoreFoundation', '-lobjc',
                    '-install_name', '/hakios/lib/' + dest.name, source, '-o', dest], check=True)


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
    player = tmp / 'rwtouch.c'
    shutil.copyfile(source / player.name, player)
    subprocess.run(['patch', '--batch', '--fuzz=0', player, '-i', HERE / 'kernel-touch.patch'], check=True)
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    build = [clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
             f'-fuse-ld={ld}', '-Wl,-adhoc_codesign']
    if qualify:
        text = player.read_text()
        done = '    puts("performance-touch: taps: the script is done");\n'
        require(text.count(done) == 1, 'missing gesture completion')
        player.write_text(text.replace(done, done + '''    fflush(stdout);
    button(HAKIOS_BUTTON_LOCK, 80);
    sleep(4);
    button(HAKIOS_BUTTON_LOCK, 80);
    sleep(2);
    execl("/hakios/sbin/performance-qualification", "/hakios/sbin/performance-qualification", (char *)NULL);
    perror("performance-qualification: exec");
    puts("ace6-qual: done io=0 vm=0");
    return 1;
'''))
        subprocess.run([*build, '-Wall', '-Werror', HERE / 'PerformanceQualification.c',
                        '-o', dest.parent / 'performance-qualification'], check=True)
    subprocess.run([*build, '-I', source, player, '-o', dest], check=True)


def build_shader_cache_registration(tmp, dest, extended_cache=False, presentation_perf=False,
                                    pipeline_cache=False):
    upstream = HERE.parents[4] / 'references/k90-userland/userland/src/inject'
    for path in upstream.glob('sb_metal*'):
        if path.is_file():
            (tmp / path.name).write_text(path.read_text().replace('/annibale/lib/', '/hakios/lib/'))
    source = tmp / 'sb_metal_experiment.m'
    sequence = tmp / 'sb_metal_registration_sequence.inc'
    sequence.write_text(sequence.read_text().replace('"/hakios/lib/libannibale-sb26.dylib"', 'NULL'))
    text = source.read_text()
    entry = '__attribute__((constructor)) static void install(void)'
    call = '        run_sequence(getprogname(),'
    require(text.count(entry) == text.count(call) == 1, 'PLQ110 Metal registration changed')
    widget_cache = ('        if (!strcmp(getprogname(), "WidgetRenderer_Default")) {\n'
                    '            if ([build isEqual:@"23G90"]) ace6_select_shader_cache(getprogname());\n'
                    '            return;\n'
                    '        }\n') if extended_cache else ''
    source.write_text(text.replace(entry, '#include "ShaderCacheEnv.inc"\n' + entry).replace(call,
        widget_cache + '        if (metal_target(getprogname()) && [build isEqual:@"23G90"])\n'
        '            ace6_select_shader_cache(getprogname());\n' + call).replace(
        'getenv("ANNIBALE_SB_METAL")', '(getenv("ANNIBALE_SB_METAL") ?: "1")'))
    clang = Path(os.environ.get('CC_IOS', '/opt/unixnu-linux/llvm/bin/clang'))
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.0', '-isysroot', sdk, '-Os',
                    f'-fuse-ld={ld}', '-Wl,-adhoc_codesign', '-fno-objc-arc', '-fblocks',
                    '-framework', 'Foundation', '-framework', 'IOKit', '-framework', 'Metal',
                    '-framework', 'UIKit', '-lobjc', '-I', HERE, '-dynamiclib',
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
    source = tmp / 'net_test.m'
    text = (P['COMMON'] / 'userland/userland/src/net_test.m').read_text()
    gate = 'strcmp(word, "wifi=1") == 0'
    require(text.count(gate) == 1, 'common Wi-Fi configuration gate changed')
    source.write_text(text.replace(gate, 'strcmp(word, "ace6_wifi=1") == 0'))
    clang = Path(os.environ.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin')) / 'clang'
    sdk = os.environ.get('DARWIN_SDK', '/root/hakios26-sdk/iPhoneOS26.5.sdk')
    ld = os.environ.get('DARWIN_DYLIB_LD', '/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld')
    target = tree / 'bin/net_test'
    target.parent.mkdir(exist_ok=True)
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.5', '-isysroot', sdk, '-Os',
                    f'--ld-path={ld}', '-Wl,-adhoc_codesign', '-fobjc-arc', '-framework', 'Foundation',
                    '-framework', 'SystemConfiguration', '-framework', 'Network', source, '-o', target], check=True)
    settings = 'lib/libace6-wifi-settings.dylib'
    # The resident System predates Common's statusbar library with the bounded CoreBluetooth barrier.
    barrier = tmp / 'cb_barrier.c'
    shutil.copyfile(P['COMMON'] / 'darwin/userland/cb_barrier.c', barrier)
    subprocess.run(['patch', '--batch', '--fuzz=0', barrier, '-i',
                    BOARD / 'wifi/common-cb-barrier.patch'], check=True)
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
              full_perf=False, wifi=None, original=None, wifi_test=None, ipa=None, trace_screenshot=False):
    tree = tmp / 'aux'
    tree.mkdir()
    P['extract_auxiliary'](base / 'auxiliary.apfs', tree)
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
        stage_job_cache(base / 'system-23g90.apfs', tree, tap_args, original if wifi else None,
                        bool(wifi_test), ipa)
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
    conf.write_text(registration + conf.read_text())
    for name in (*LIBS, 'lib/AnnibaleMetal.bundle/Info.plist'):
        dest = tree / name
        dest.parent.mkdir(exist_ok=True, parents=True)
        if shader_cache and name == LIBS[2]:
            build_shader_cache_registration(tmp, dest, extended_cache, presentation_perf, pipeline_cache)
        else:
            shutil.copy2(build / name, dest)
        files[name] = sha(dest)
    (tree / 'fw').mkdir()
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
    parser.add_argument('--ramlog', action='store_true', help='PLQ110 reserved RAM exit log, requires rooted Android for retrieval')
    parser.add_argument('--trace-init', action='store_true', help='Allow time to read USB logs during GPU initialization')
    parser.add_argument('--wifi-firmware', type=Path, help='PLQ110 firmware and MAC collected by wifi/read-factory.py')
    parser.add_argument('--wifi-test', type=Path, help='JSON credentials for a one-boot WPA2 test network')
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
    require(not args.ufs_nvram or args.ufs_data, '--ufs-nvram requires --ufs-data')
    require(not args.wifi_firmware or args.ufs_data, '--wifi-firmware requires the UFS Data volume')
    require(not args.wifi_test or args.wifi_firmware, '--wifi-test requires --wifi-firmware')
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
    sources = check_sources()
    reflection = 'air_metal_reflection.h'
    abi = sha(args.build / 'metal-src' / reflection)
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
    segments, entry, chains, pac, dyld = P['inspect_macho'](raw)
    require(pac and not dyld and chains and min(s[0] for s in segments) == 0xfffffff007004000,
            'bad arm64e kernel')
    fixups = P['kernel_fixups'](chains, segments)
    require(fixups == 5, 'unexpected common fixups')
    # Use the same RAMFS and compressor budget as the v126 desktop, with no legacy GPU switches.
    cmd = ('rd=md0 cpus=8 ufs=0 buttons=1 touchscreen=1 gpu=0 launchd_unsecure_cache=1 '
           'cpufreq=1 cpufreq_mhz=3100 ace6_sched=1 '
           'loader_return_after=180 caenv=CA_DISABLE_BACKDROP_CACHE=1 '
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
    else:
        cmd += ' gpu_log=0'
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
    limit = 1023 - len('debug=0x8 ') if args.joint_perf_full else 1022
    if wifi:
        limit = 1023 - len('debug=0x8 serial=3 lowdma=0xffffffff lowdma_mb=128 hakios_bar_y=2800 ')
    require(len(cmd.encode()) <= limit, 'boot arguments exceed init buffer')
    stage = 'ace6-stage1-ramboot'
    info = json.loads((args.stage1 / (stage + '.json')).read_text())
    require(info['purpose'] == 'usb-ram-root' and info['image_sha256'] == sha(args.stage1 / (stage + '.img')),
            'wrong USB stage1')
    with tempfile.TemporaryDirectory(dir=out.parent) as staging, tempfile.TemporaryDirectory() as scratch:
        target = Path(staging)
        if args.boot_dictionaries:
            local_boot = target / root.name
            size = dictionary_boot(root, system, args.original, Path(scratch), local_boot)
            hashes[root.name] = sha(local_boot)
            root = out / local_boot.name
        image = target / 'auxiliary.apfs'
        graphics, keyboard, symbols, ipa_files = auxiliary(base, args.build, image, Path(scratch),
                                                args.ufs_root, args.tap_script, args.kernel_taps,
                                                latency_perf, grouped_io, presentation_perf, delivery_perf,
                                                args.joint_perf_full,
                                                (args.wifi_firmware, wifi) if wifi else None, args.original,
                                                args.wifi_test, ipa, args.trace_screenshot)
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
