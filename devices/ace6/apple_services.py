#!/usr/bin/env python3
"""Compare 23G90 launchd jobs and stage opt-in Ace 6 service policies."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import runpy
import tempfile


BOARD = Path(__file__).resolve().parent
CACHE = 'System/Library/xpc/launchd.plist'
VERSION = 'System/Library/CoreServices/SystemVersion.plist'
GROUPS = {
    'clock': ('timed',),
    'account': ('accountsd', 'akd', 'appleaccountd'),
    'store': ('amsaccountsd', 'appstored', 'itunesstored', 'appstorecomponentsd',
              'jetpackassetd', 'storekitd', 'installcoordinationd', 'nsurlsessiond'),
    'icloud': ('cloudd', 'ckdiscretionaryd', 'SecureBackupDaemon', 'cloudphotod', 'syncdefaultsd'),
    'drive': ('FileProvider', 'bird'),
    'apns': ('apsd',),
}
OBSERVE_ONLY = (
    'securityd', 'trustd', 'fairplayd.H2',
    'mobile.installd', 'cdpd', 'identityservicesd', 'mobileactivationd', 'dasd',
    'duetexpertd', 'runningboardd', 'cloudsettingssyncagent', 'mobile.keybagd',
    'backupd', 'mobileassetd',
)
TRIGGERS = ('RunAtLoad', 'KeepAlive', 'StartInterval', 'StartCalendarInterval',
            'WatchPaths', 'QueueDirectories', 'StartOnMount', 'LaunchEvents')
ON_DEMAND = frozenset(GROUPS['icloud'] + GROUPS['drive'])
RESTORE_MISSING = frozenset({'bird', 'syncdefaultsd'})
EVENT_STREAMS = frozenset({'com.apple.notifyd.matching', 'com.apple.distnoted.matching',
                           'com.apple.nsurlsessiond-events'})


def read_file(volume, path):
    entry = volume.lookup('/' + path.lstrip('/'))
    if not entry:
        raise ValueError(f'Missing System file: {path}')
    return volume.inode(entry[0]).contents()


def stock_jobs(original, system, names):
    """Resolve by label, since e.g. CloudSettingsSyncAgent has mixed-case filenames."""
    for version in ((original / VERSION).read_bytes(), read_file(system, VERSION)):
        if plistlib.loads(version).get('ProductBuildVersion') != '23G90':
            raise ValueError('Expected 23G90 rootfs and System')
    wanted = {'com.apple.' + name for name in names}
    result = {}
    for path, job in plistlib.loads((original / CACHE).read_bytes())['LaunchDaemons'].items():
        label = job.get('Label')
        if label not in wanted:
            continue
        if label in result:
            raise ValueError(f'Duplicate stock job: {label}')
        result[label] = (path, job)
    missing = wanted - result.keys()
    if missing:
        raise ValueError(f'Missing stock jobs: {sorted(missing)}')
    return result


def executable(job):
    return job.get('Program') or job['ProgramArguments'][0]


def matches_system(original, volume, job):
    path = executable(job)
    return read_file(volume, path) == (original / path.lstrip('/')).read_bytes()


def launch_triggers(name, stock):
    if name in ON_DEMAND:
        # CloudKit and Drive piggyback on existing Mach services. Keep periodic
        # maintenance out of the first qualification payload.
        return {}
    if name in ('timed', 'apsd'):
        return {key: stock[key] for key in TRIGGERS if key in stock}

    selected = {}
    events = {key: value for key, value in stock.get('LaunchEvents', {}).items() if key in EVENT_STREAMS}
    if events:
        selected['LaunchEvents'] = events
    if name == 'nsurlsessiond':
        selected['QueueDirectories'] = stock['QueueDirectories']
    if name == 'installcoordinationd':
        selected['KeepAlive'] = stock['KeepAlive']
    return selected


def stage(jobs, original, volume, groups):
    """Validate the whole selection before changing any jobs in the cache."""
    names = {name for group in groups for name in GROUPS[group]}
    selected = stock_jobs(original, volume, names)
    updates = {}
    for label, (path, stock) in sorted(selected.items()):
        name = label.removeprefix('com.apple.')
        if not matches_system(original, volume, stock):
            raise ValueError(f'System executable differs from 23G90: {label}')
        endpoints = stock.get('MachServices', {})
        if not endpoints or stock.get('Disabled', False):
            raise ValueError(f'No enabled stock Mach services for {label}')
        for other_path, other in {**jobs, **updates}.items():
            if path == other_path:
                continue
            if label == other.get('Label') or endpoints.keys() & other.get('MachServices', {}).keys():
                raise ValueError(f'Conflicting launchd registration for {label} at {other_path}')

        current = jobs.get(path)
        if current is None:
            if name not in RESTORE_MISSING:
                raise ValueError(f'Missing base launchd job: {label}')
            current = stock
        for key in ('Label', 'Program', 'ProgramArguments', 'MachServices', 'UserName', 'Disabled'):
            if current.get(key) != stock.get(key):
                raise ValueError(f'Unexpected {key} for {label}')

        # Keep the Ace 6 job metadata and native endpoints while changing its schedule.
        job = {key: value for key, value in current.items() if key not in TRIGGERS}
        job.update(launch_triggers(name, stock))
        updates[path] = job
    jobs.update(updates)


def verify_jobs(original, volume, base, active, groups, stock):
    """Compare all profile-controlled jobs to a fresh staging of the System cache."""
    expected = base.copy()
    stage(expected, original, volume, groups)
    managed = {'com.apple.' + name for names in GROUPS.values() for name in names}
    for label in sorted(managed):
        path, job = stock[label]
        if active.get(path) != expected.get(path):
            raise ValueError(f'Packaged job differs from staged {label}')
        for other_path, other in active.items():
            if other_path != path and (
                    other.get('Label') == label or
                    path in expected and job['MachServices'].keys() & other.get('MachServices', {}).keys()):
                raise ValueError(f'Conflicting packaged registration for {label} at {other_path}')


def audit(original, system, payload, *, verify=False, expected_groups=None, expected_kernel=None):
    """Read the actual embedded RAM disk, even if there is no auxiliary sidecar."""
    helpers = runpy.run_path(str(BOARD / 'gpu/package-turnip-ios26.py'))
    digest = helpers['digest']
    verify = verify or expected_groups is not None or expected_kernel is not None
    manifest = json.loads(payload.with_suffix('.xnup.json').read_bytes())
    groups = manifest.get('apple_services', [])
    if verify:
        if not isinstance(groups, list) or any(not isinstance(group, str) or group not in GROUPS
                                               for group in groups):
            raise ValueError('Invalid Apple service groups in XNUP manifest')
        if expected_groups is not None and set(groups) != set(expected_groups):
            raise ValueError('Apple service groups do not match the requested selection')
    data = payload.read_bytes()
    if digest(data) != manifest['payload_sha256']:
        raise ValueError('XNUP digest mismatch')
    entries = helpers['payload_entries'](data)
    ramdisk = entries['ramdisk']
    kernel_digest = digest(entries['kernel'])
    if digest(ramdisk) != manifest['entry_sha256']['ramdisk']:
        raise ValueError('RAM disk digest mismatch')
    if verify:
        if ({name: digest(entry) for name, entry in entries.items()} != manifest['entry_sha256'] or
                {name: len(entry) for name, entry in entries.items()} != manifest['entry_bytes']):
            raise ValueError('XNUP entry digest or size mismatch')
        if expected_kernel is not None and kernel_digest != digest(expected_kernel.read_bytes()):
            raise ValueError('XNUP kernel does not match the requested binary')
        if groups:
            storage = {'ace6_ufs_ro': '2', 'root_apfs': 'ufs_darwin', 'ace6_data': '1', 'var_apfs': '1'}
            flags = entries['cmdline'].removesuffix(b'\0').decode().split()
            for key, value in storage.items():
                if [flag for flag in flags if flag.startswith(key + '=')] != [f'{key}={value}']:
                    raise ValueError(f'XNUP is missing the required UFS/APFS Data setting for {key}')
    with system.open('rb') as image:
        if hashlib.file_digest(image, 'sha256').hexdigest() != manifest['system_sha256']:
            raise ValueError('System digest mismatch')
    with tempfile.TemporaryDirectory() as directory:
        image = Path(directory) / 'auxiliary.apfs'
        image.write_bytes(ramdisk)
        container = helpers['Container'](image)
        try:
            aux = helpers['pick_volume'](container, 'Hakios')
            cache = read_file(aux, 'xpc/launchd.plist')
            ram = plistlib.loads(cache)['LaunchDaemons']
        finally:
            container.close()

    container = helpers['Container'](system)
    try:
        volume = helpers['pick_volume'](container, 'System')
        base = plistlib.loads(read_file(volume, CACHE))['LaunchDaemons']
        names = set(OBSERVE_ONLY).union(*GROUPS.values())
        selected = stock_jobs(original, volume, names)
        if verify:
            verify_jobs(original, volume, base, ram, groups, selected)
        rows = {}
        for label, (path, stock) in sorted(selected.items()):
            active = ram.get(path, {})
            rows[label] = {
                'executable_matches': matches_system(original, volume, stock),
                'system_job': path in base,
                'auxiliary_job': path in ram,
                'mach_matches': path in ram and active.get('MachServices') == stock.get('MachServices'),
                'different_triggers': [key for key in TRIGGERS if active.get(key) != stock.get(key)],
            }
        return {'build': '23G90', 'apple_services': groups, 'verified': verify,
                'kernel_sha256': kernel_digest,
                'system_jobs': len(base), 'auxiliary_jobs': len(ram),
                'cache_sha256': hashlib.sha256(cache).hexdigest(), 'services': rows}
    finally:
        container.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Audit PLQ110 Apple services offline (Linux / WSL)')
    parser.add_argument('--original', type=Path, required=True, help='Extracted 23G90 rootfs')
    parser.add_argument('--system', type=Path, required=True, help='UFS System APFS image')
    parser.add_argument('--payload', type=Path, required=True, help='XNUP with adjacent .xnup.json')
    parser.add_argument('--verify', action='store_true',
                        help='Verify entry hashes, selected jobs and UFS/APFS Data arguments')
    parser.add_argument('--expect-service', action='append', choices=GROUPS,
                        help='Require these exact groups (repeatable, implies --verify)')
    parser.add_argument('--expect-kernel', type=Path, help='Require this kernel binary (implies --verify)')
    args = parser.parse_args()
    try:
        report = audit(args.original, args.system, args.payload,
                       verify=args.verify,
                       expected_groups=args.expect_service, expected_kernel=args.expect_kernel)
    except ValueError as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report, indent=2))
