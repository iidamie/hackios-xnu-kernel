#!/usr/bin/env python3
"""Compare 23G90 launchd jobs and stage opt-in Ace 6 service policies."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import runpy
import struct
import tempfile


BOARD = Path(__file__).resolve().parent
FAIRPLAY = runpy.run_path(str(BOARD / 'fairplay_services.py'))
CACHE = 'System/Library/xpc/launchd.plist'
VERSION = 'System/Library/CoreServices/SystemVersion.plist'
PROFILE_VERSION = 2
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
NATIVE_DEPENDENCIES = {
    'account': {
        'notifyd': 'com.apple.system.notification_center',
        'securityd': 'com.apple.securityd',
        'timed': 'com.apple.timed.xpc',
        'trustd': 'com.apple.trustd',
    },
    'store': {
        'accountsd': 'com.apple.accountsd.accountmanager',
        'configd': 'com.apple.SystemConfiguration.DNSConfiguration',
        'fairplayd.H2': 'com.apple.fairplayd.xpc',
        'lsd': 'com.apple.lsd.installation',
        'mDNSResponder.reloaded': 'com.apple.dnssd.service',
        'mobile.installd': 'com.apple.mobile.installd',
        'securityd': 'com.apple.securityd',
        'trustd': 'com.apple.trustd',
    },
    'apns': {
        'configd': 'com.apple.SystemConfiguration.DNSConfiguration',
        'mDNSResponder.reloaded': 'com.apple.dnssd.service',
        'notifyd': 'com.apple.system.notification_center',
        'securityd': 'com.apple.securityd',
        'timed': 'com.apple.timed.xpc',
        'trustd': 'com.apple.trustd',
    },
}
JOB_IDENTITY = ('Label', 'Program', 'ProgramArguments', 'MachServices', 'UserName', 'GroupName',
                'Disabled', 'SandboxProfile', '_SandboxProfile')
AUTHKIT_EXTENSIONS = ('AKSecondFactorAlert', 'AKSecondFactorEntryAlert')
STORE_STARTUP = {'amsaccountsd': 'RunAtLoad', 'itunesstored': 'KeepAlive'}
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
    entry = volume.lookup(path)
    reference = original / path.lstrip('/')
    if not entry or not reference.is_file():
        return False
    inode = volume.inode(entry[0])
    return inode.is_reg and inode.contents() == reference.read_bytes()


def launch_triggers(name, stock, profile_version):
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
    if profile_version >= 2 and name in STORE_STARTUP:
        key = STORE_STARTUP[name]
        selected[key] = stock[key]
    return selected


def check_registration(jobs, path, stock, endpoint=None, *, source='launchd'):
    label = stock['Label']
    endpoints = stock.get('MachServices', {})
    if not endpoints or stock.get('Disabled', False) or (endpoint is not None and endpoint not in endpoints):
        raise ValueError(f'No enabled stock Mach services for {label}')
    for other_path, other in jobs.items():
        if other_path != path and (label == other.get('Label')
                                   or endpoints.keys() & other.get('MachServices', {}).keys()):
            raise ValueError(f'Conflicting {source} registration for {label} at {other_path}')


def check_identity(current, stock):
    for key in JOB_IDENTITY:
        if current.get(key) != stock.get(key):
            raise ValueError(f"Unexpected {key} for {stock['Label']}")


def verify_dependencies(jobs, original, volume, groups):
    endpoints = {}
    for group in groups:
        endpoints.update(NATIVE_DEPENDENCIES.get(group, {}))
    if not endpoints:
        return []
    stock = stock_jobs(original, volume, endpoints)
    for label, (path, job) in stock.items():
        if path not in jobs:
            raise ValueError(f'Missing native service dependency: {label}')
        if not matches_system(original, volume, job):
            raise ValueError(f'System executable differs from 23G90: {label}')
        check_identity(jobs[path], job)
        check_registration(jobs, path, job, endpoints[label.removeprefix('com.apple.')])
    return sorted(stock)


def verify_bundle(original, volume, path, executable_name, identifier, *, reference_optional=False):
    info = plistlib.loads(read_file(volume, f'{path}/Info.plist'))
    if (info.get('CFBundleIdentifier'), info.get('CFBundleExecutable')) != (identifier, executable_name):
        raise ValueError(f'Unexpected identity for native bundle: {path}')
    executable_path = f'{path}/{executable_name}'
    entry = volume.lookup(executable_path)
    if not entry:
        raise ValueError(f'Missing native bundle executable: {executable_path}')
    inode = volume.inode(entry[0])
    if not inode.is_reg:
        raise ValueError(f'Native bundle executable is not a regular file: {executable_path}')
    data = inode.contents()
    if len(data) < 32:
        raise ValueError(f'Invalid native bundle executable: {executable_path}')
    magic, cpu, _, filetype = struct.unpack_from('<4I', data)
    if (magic, cpu, filetype) != (0xfeedfacf, 0x0100000c, 2):
        raise ValueError(f'Expected an arm64 Mach-O executable: {executable_path}')
    reference = original / executable_path.lstrip('/')
    if reference_optional and not reference.is_file():
        return 'System03'
    if not reference.is_file() or reference.read_bytes() != data:
        raise ValueError(f'Native bundle executable differs from 23G90: {executable_path}')
    return '23G90 rootfs'


def verify_native_ui(original, volume, cache, groups):
    bundles = {}
    if 'account' in groups:
        for name in ('Preferences', 'AppleIDSetupUIService', 'AuthKitUIService'):
            bundles[name] = verify_bundle(original, volume, f'/Applications/{name}.app', name,
                                          f'com.apple.{name}')
        stock_extensions = plistlib.loads((original / CACHE).read_bytes())['AppExtensions']
        for name in AUTHKIT_EXTENSIONS:
            path = f'/System/Library/PrivateFrameworks/AuthKitUI.framework/PlugIns/{name}.appex'
            if path not in stock_extensions or cache.get('AppExtensions', {}).get(path) != stock_extensions[path]:
                raise ValueError(f'Missing or altered AuthKit extension registration: {name}')
            bundles[name] = verify_bundle(original, volume, path, name, f'com.apple.AuthKitUI.{name}')
    if 'store' in groups:
        bundles['AppStore'] = verify_bundle(original, volume, '/Applications/AppStore.app', 'AppStore',
                                            'com.apple.AppStore', reference_optional=True)
    return bundles


def stage(jobs, original, volume, groups, *, profile_version=PROFILE_VERSION):
    """Validate the whole selection before changing any jobs in the cache."""
    names = {name for group in groups for name in GROUPS[group]}
    selected = stock_jobs(original, volume, names)
    updates = {}
    for label, (path, stock) in sorted(selected.items()):
        name = label.removeprefix('com.apple.')
        if not matches_system(original, volume, stock):
            raise ValueError(f'System executable differs from 23G90: {label}')
        check_registration({**jobs, **updates}, path, stock)

        current = jobs.get(path)
        if current is None:
            if name not in RESTORE_MISSING:
                raise ValueError(f'Missing base launchd job: {label}')
            current = stock
        check_identity(current, stock)

        # Keep the Ace 6 job metadata and native endpoints while changing its schedule.
        job = {key: value for key, value in current.items() if key not in TRIGGERS}
        job.update(launch_triggers(name, stock, profile_version))
        updates[path] = job
    dependency_groups = groups if profile_version >= 2 else [group for group in groups if group == 'apns']
    verify_dependencies({**jobs, **updates}, original, volume, dependency_groups)
    jobs.update(updates)


def verify_jobs(original, volume, base, active, groups, stock, *, profile_version=PROFILE_VERSION):
    """Compare all profile-controlled jobs to a fresh staging of the System cache."""
    expected = base.copy()
    stage(expected, original, volume, groups, profile_version=profile_version)
    managed = {'com.apple.' + name for names in GROUPS.values() for name in names}
    for label in sorted(managed):
        path, job = stock[label]
        if active.get(path) != expected.get(path):
            raise ValueError(f'Packaged job differs from staged {label}')
        if path in expected:
            check_registration(active, path, job, source='packaged')
        elif any(other.get('Label') == label for other in active.values()):
            raise ValueError(f'Unexpected packaged registration for {label}')


def audit(original, system, payload, *, verify=False, expected_groups=None, expected_kernel=None):
    """Read the actual embedded RAM disk, even if there is no auxiliary sidecar."""
    helpers = runpy.run_path(str(BOARD / 'gpu/package-turnip-ios26.py'))
    digest = helpers['digest']
    verify = verify or expected_groups is not None or expected_kernel is not None
    manifest = json.loads(payload.with_suffix('.xnup.json').read_bytes())
    groups = manifest.get('apple_services', [])
    profile_version = manifest.get('apple_services_profile_version', 1)
    if verify:
        if type(profile_version) is not int or profile_version not in (1, PROFILE_VERSION):
            raise ValueError('Unsupported Apple service profile version')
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
        fairplay_audit = None
        try:
            aux = helpers['pick_volume'](container, 'Hakios')
            cache = read_file(aux, 'xpc/launchd.plist')
            ram_cache = plistlib.loads(cache)
            ram = ram_cache['LaunchDaemons']
            if verify and FAIRPLAY['KEY'] in manifest:
                fairplay_audit = FAIRPLAY['verify_aux'](
                    aux, read_file, ram, manifest[FAIRPLAY['KEY']])
        finally:
            container.close()

    container = helpers['Container'](system)
    try:
        volume = helpers['pick_volume'](container, 'System')
        base = plistlib.loads(read_file(volume, CACHE))['LaunchDaemons']
        names = set(OBSERVE_ONLY).union(*GROUPS.values())
        selected = stock_jobs(original, volume, names)
        native = {}
        apns = {}
        if verify:
            verify_jobs(original, volume, base, ram, groups, selected, profile_version=profile_version)
            account_store = set(groups) & {'account', 'store'}
            if profile_version >= 2 and account_store:
                native = {
                    'dependencies': verify_dependencies(ram, original, volume, sorted(account_store)),
                    'bundles': verify_native_ui(original, volume, ram_cache, account_store),
                }
            if 'apns' in groups:
                apns = {'dependencies': verify_dependencies(ram, original, volume, ('apns',))}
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
        return {'build': '23G90', 'apple_services': groups, 'profile_version': profile_version,
                'verified': verify, 'native_account_store': native, 'native_apns': apns,
                'fairplay_services': fairplay_audit,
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
