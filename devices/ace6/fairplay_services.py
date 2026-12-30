#!/usr/bin/env python3
"""Validate and stage the opt-in on-device FairPlay identity service bundle.

The service executables are built from the attributed reference implementation
and remain local build inputs. Apple binaries and device credentials never
belong in this repository.
"""

import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import sys


REFERENCE_REPOSITORY = 'https://github.com/GIT-LINCC/nx789j-hakios-ios26'
REFERENCE_COMMIT = 'f8cc66343be075d99d8eba204110374ce1972001'
LEGACY_PROFILE = 'identity-apns'
LEGACY_SCHEMA = 1
IDS_PROFILE = 'identity-apns-ids'
IDS_SCHEMA = 2
PROFILE = 'identity-apns-ids-appstore'
SCHEMA = 3
MAX_ARTIFACT = 64 << 20
MAX_MANIFEST = 64 << 10
MAX_INJECT = 4096
ROOT = 'fairplay'
KEY = 'fairplay_services'

STORE_INJECT_PATH = f'/{ROOT}/lib/fairplay/libredwood26_store.dylib'
INSTALLER_INJECT_PATH = f'/{ROOT}/lib/fairplay/libredwood26_fp.dylib'
INJECT_PATH = STORE_INJECT_PATH
LEGACY_INJECT_TARGETS = ('accountsd', 'akd', 'appleaccountd', 'Preferences')
IDS_INJECT_TARGETS = LEGACY_INJECT_TARGETS + ('identityservicesd',)
INJECT_TARGETS = IDS_INJECT_TARGETS + (
    'AppStore', 'appstored', 'amsaccountsd', 'amsengagementd',
    'storekitd', 'itunesstored', 'jetpackassetd',
)
INSTALLER_INJECT_TARGETS = ('installd',)
STORE_INJECT_LINE = f"{STORE_INJECT_PATH} {' '.join(INJECT_TARGETS)}\n"
INSTALLER_INJECT_LINE = (
    f"{INSTALLER_INJECT_PATH} {' '.join(INSTALLER_INJECT_TARGETS)}\n")
IDS_INJECT_LINE = f"{STORE_INJECT_PATH} {' '.join(IDS_INJECT_TARGETS)}\n"
LEGACY_INJECT_LINE = f"{STORE_INJECT_PATH} {' '.join(LEGACY_INJECT_TARGETS)}\n"
INJECT_LINE = STORE_INJECT_LINE
MARKER = '/private/var/hakios_sapd/anisette_url.txt'
LOOPBACK_URL = 'http://127.0.0.1:6969'

ANISETTE_JOB = '/System/Library/LaunchDaemons/com.hakios.fairplay.anisette.plist'
NAC_JOB = '/System/Library/LaunchDaemons/com.hakios.fairplay.nac.plist'

# The reference commit raises these stock jobs' Jetsam limits so the IDS
# validation bridge and its companion iMessage daemons remain resident. Ace 6
# keeps Jetsam properties in the launchd job cache rather than a separate V53
# plist, so stage the same limits into the cached jobs.
SYSTEM_JOBS = {
    '/System/Library/LaunchDaemons/com.apple.identityservicesd.plist': {
        'label': 'com.apple.identityservicesd',
        'executable': '/System/Library/PrivateFrameworks/IDS.framework/identityservicesd.app/identityservicesd',
        'limits': {'ActiveSoftMemoryLimit': 96, 'InactiveHardMemoryLimit': 72},
    },
    '/System/Library/LaunchDaemons/com.apple.imagent.plist': {
        'label': 'com.apple.imagent',
        'executable': '/System/Library/PrivateFrameworks/IMCore.framework/imagent.app/imagent',
        'limits': {'ActiveSoftMemoryLimit': 80, 'InactiveHardMemoryLimit': 64},
    },
    '/System/Library/LaunchDaemons/com.apple.imtransferagent.plist': {
        'label': 'com.apple.imcore.imtransferagent',
        'executable': '/System/Library/PrivateFrameworks/IMTransferServices.framework/IMTransferAgent.app/IMTransferAgent',
        'limits': {'ActiveSoftMemoryLimit': 64, 'InactiveHardMemoryLimit': 48},
    },
}

PROFILE_SPECS = {
    (LEGACY_SCHEMA, LEGACY_PROFILE): {
        'targets': LEGACY_INJECT_TARGETS,
        'inject_lines': {STORE_INJECT_PATH: LEGACY_INJECT_LINE},
        'upgrade_schemas': (),
        'protected_jobs': (),
    },
    (IDS_SCHEMA, IDS_PROFILE): {
        'targets': IDS_INJECT_TARGETS,
        'inject_lines': {STORE_INJECT_PATH: IDS_INJECT_LINE},
        'upgrade_schemas': (LEGACY_SCHEMA,),
        'protected_jobs': tuple(SYSTEM_JOBS),
    },
    (SCHEMA, PROFILE): {
        'targets': INJECT_TARGETS,
        'inject_lines': {
            STORE_INJECT_PATH: STORE_INJECT_LINE,
            INSTALLER_INJECT_PATH: INSTALLER_INJECT_LINE,
        },
        'upgrade_schemas': (LEGACY_SCHEMA, IDS_SCHEMA),
        'protected_jobs': tuple(SYSTEM_JOBS),
    },
}

MACH_MAGIC = 0xfeedfacf
CPU_ARM64 = 0x0100000c
MH_EXECUTE = 2
MH_DYLIB = 6
LC_REQ_DYLD = 0x80000000
LC_LOAD_DYLIB = 0x0c
LC_ID_DYLIB = 0x0d
LC_CODE_SIGNATURE = 0x1d
LC_LOAD_WEAK_DYLIB = LC_REQ_DYLD | 0x18
LC_RPATH = LC_REQ_DYLD | 0x1c
LC_REEXPORT_DYLIB = LC_REQ_DYLD | 0x1f
LC_LOAD_UPWARD_DYLIB = LC_REQ_DYLD | 0x23
DYLIB_COMMANDS = {
    LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB, LC_LOAD_UPWARD_DYLIB,
}

ROLES = {
    'anisette': {
        'name': 'redwood_anisetted',
        'path': f'bin/{ROOT}/redwood_anisetted',
        'runtime': f'/{ROOT}/bin/fairplay/redwood_anisetted',
        'kind': MH_EXECUTE,
        'abi': 'arm64e',
        'mode': 0o755,
        'markers': (
            b'/v1/fairplay/auto_enroll',
            b'/login_code',
            b'X-Redwood-GSA-Client-Info',
            b'X-Redwood-GSA-Device-Id',
            b'apple-auth',
        ),
    },
    'nac': {
        'name': 'redwood_nacd',
        'path': f'bin/{ROOT}/redwood_nacd',
        'runtime': f'/{ROOT}/bin/fairplay/redwood_nacd',
        'kind': MH_EXECUTE,
        'abi': 'arm64',
        'mode': 0o755,
        'markers': (
            b'nac-sign',
            b'deviceActivation?device=MacOS',
            b'apns_identity.p12',
            b'3ce4f8abcfadbd1728983b7f55b23098ef2ac14a3ea6f821d43e47dd79bbd145',
            b'31f8c66c156050454a3545136098aa1eeddd864f19c59672618198cdef98834f',
            b'/private/var/hakios_sapd/nac_signer.conf',
            b'ids-validation',
            b'Gq3489ugfi',
            b'kernelcache.release.mac14g',
            b'initializeValidation',
            b'# managed-by: redwood_nacd',
            b'enabled=1',
            b'endpoint=127.0.0.1:',
            b'--test-ids-validation',
        ),
    },
    'identity': {
        'name': 'libredwood26_store.dylib',
        'path': f'lib/{ROOT}/libredwood26_store.dylib',
        'runtime': f'/{ROOT}/lib/fairplay/libredwood26_store.dylib',
        'kind': MH_DYLIB,
        'abi': 'arm64e',
        'mode': 0o644,
        'markers': (
            b'/private/var/hakios_sapd/anisette_url.txt',
            b'AKNativeAnisetteService',
            b'AKAnisetteProvisioningService',
            b'/private/var/hakios_sapd/nac_signer.conf',
            b'IDSValidationQueue',
            b'SecKeyP256Private',
            b'compactPrivateKeyWithAccessControl:',
            b'getPrivateKeyRefWithError:',
            b'handleResponseDictionary:',
        ),
    },
    'fpdec': {
        'name': 'redwood_fpdec',
        'path': f'bin/{ROOT}/redwood_fpdec',
        'runtime': f'/{ROOT}/bin/fairplay/redwood_fpdec',
        'kind': MH_EXECUTE,
        'abi': 'arm64e',
        'mode': 0o755,
        'markers': (
            b'/dev/hakios_fp',
            b'--scan-installed',
            b'--kernel-register',
            b'fpsenr1',
            b'fpsenr2',
            b'/private/var/hakios/fairplay',
        ),
    },
    'installer': {
        'name': 'libredwood26_fp.dylib',
        'path': f'lib/{ROOT}/libredwood26_fp.dylib',
        'runtime': f'/{ROOT}/lib/fairplay/libredwood26_fp.dylib',
        'kind': MH_DYLIB,
        'abi': 'arm64e',
        'mode': 0o644,
        'markers': (
            b'/v1/fairplay/decrypt',
            b'.rw_fpdec_req_',
            b'.rw_fpdec_armed',
            b'finalizeInstallationWithError:',
            b'validateSinfWithError:',
        ),
    },
}

ROLE_SETS = {
    LEGACY_SCHEMA: ('anisette', 'nac', 'identity'),
    IDS_SCHEMA: ('anisette', 'nac', 'identity'),
    SCHEMA: ('anisette', 'nac', 'identity', 'fpdec', 'installer'),
}

SCHEMA_ROLE_MARKERS = {
    (SCHEMA, 'anisette'): (
        b'/v1/fairplay/decrypt',
        f"/{ROOT}/bin/fairplay/redwood_fpdec".encode('ascii'),
    ),
    (SCHEMA, 'identity'): (
        b'/v1/fairplay/auto_enroll',
        b'plaintext IPA rewrite OK',
        b'AppInstallDownloadTask plaintext IPA fallback armed',
        b'AppInstallInstallTask injected rewritten SINF',
        b'ClonedAppStoreBuy',
        b'rw_sinf_',
    ),
    (SCHEMA, 'installer'): (b'ace6-native-apfs-preserve-clones',),
}

ENABLE_PATH = f'bin/{ROOT}/enable'
ENABLE_RUNTIME = f'/{ROOT}/bin/fairplay/enable'
ENABLE_SCRIPT = f"""#!/bin/sh
set -eu
umask 077
state=/private/var/hakios_sapd
if [ -L "$state" ] || {{ [ -e "$state" ] && [ ! -d "$state" ]; }}; then
    exit 1
fi
mkdir -p "$state" "$state/adi" "$state/nac" /private/var/hakios/fairplay
chmod 0755 "$state"
marker="$state/anisette_url.txt"
if [ -L "$marker" ] || {{ [ -e "$marker" ] && [ ! -f "$marker" ]; }}; then
    exit 1
fi
temporary="$state/.anisette_url.$$"
trap 'rm -f "$temporary"' 0 1 2 15
printf '%s\\n' '{LOOPBACK_URL}' > "$temporary"
chmod 600 "$temporary"
mv -f "$temporary" "$marker"
trap - 0 1 2 15
if [ "$#" -gt 0 ]; then
    exec "$@"
fi
""".encode('ascii')


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def _profile_spec(schema, profile):
    try:
        return PROFILE_SPECS[(schema, profile)]
    except (KeyError, TypeError) as error:
        raise ValueError('Unsupported FairPlay suite schema or profile') from error


def _roles_for_schema(schema):
    try:
        return ROLE_SETS[schema]
    except KeyError as error:
        raise ValueError('Unsupported FairPlay suite schema or profile') from error


def _unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f'Duplicate FairPlay manifest key: {key}')
        result[key] = value
    return result


def _safe_relative(name):
    if not isinstance(name, str) or not name or '\\' in name or name.startswith('/'):
        raise ValueError('Unsafe FairPlay artifact path')
    parts = name.split('/')
    if any(part in ('', '.', '..') for part in parts):
        raise ValueError('Unsafe FairPlay artifact path')
    return parts


def _artifact_file(root, name):
    parts = _safe_relative(name)
    current = root
    for part in parts:
        current = current / part
        if current.is_symlink():
            raise ValueError(f'Symlink in FairPlay artifact path: {name}')
    try:
        info = current.stat()
    except OSError as error:
        raise ValueError(f'Missing FairPlay artifact: {name}') from error
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f'FairPlay artifact is not a regular file: {name}')
    resolved = current.resolve()
    if not resolved.is_relative_to(root.resolve()):
        raise ValueError(f'FairPlay artifact escapes its directory: {name}')
    return current, info


def _command(data, offset, command):
    size = struct.unpack_from('<I', data, offset + 4)[0]
    if size < 8 or size % 4 or offset + size > len(data):
        return None
    if command == LC_RPATH:
        if size < 12:
            return None
        name = struct.unpack_from('<I', data, offset + 8)[0]
        start, limit = offset + name, offset + size
        if start < offset + 12:
            return None
    elif command in DYLIB_COMMANDS or command == LC_ID_DYLIB:
        if size < 24:
            return None
        name = struct.unpack_from('<I', data, offset + 8)[0]
        start, limit = offset + name, offset + size
        if start < offset + 24:
            return None
    else:
        return b''
    if start >= limit:
        return None
    end = data.find(b'\0', start, limit)
    if end < 0:
        return None
    try:
        return data[start:end].decode('ascii')
    except UnicodeDecodeError:
        return None


def _allowed_library(path, rpaths):
    if not path:
        return False
    if path.startswith('@rpath/'):
        return bool(rpaths) and all(
            item.startswith(('/System/Library/', '/usr/lib/')) and 'PrivateFrameworks' not in item
            for item in rpaths)
    return (path.startswith('/System/Library/') or path.startswith('/usr/lib/')) and \
        'PrivateFrameworks' not in path


def inspect_macho(data, role, schema=SCHEMA):
    """Check the architecture, linkage and signature constraints of one role."""
    spec = ROLES[role]
    if len(data) < 32:
        raise ValueError(f'Truncated Mach-O in FairPlay role: {role}')
    magic, cpu, subtype, filetype, count, command_bytes = struct.unpack_from('<6I', data)
    if magic != MACH_MAGIC or cpu != CPU_ARM64:
        raise ValueError(f'FairPlay role is not an arm64 Mach-O: {role}')
    subtype = subtype & 0xffffffff
    if spec['abi'] == 'arm64e':
        if subtype & 0xffffff != 2 or not subtype & 0x80000000:
            raise ValueError(f'FairPlay role is not arm64e PAC ABI: {role}')
    elif subtype != 0:
        raise ValueError(f'FairPlay role must use non-PAC arm64: {role}')
    if filetype != spec['kind']:
        raise ValueError(f'Unexpected Mach-O file type for FairPlay role: {role}')
    if count == 0 or count > 4096 or command_bytes < count * 8 or 32 + command_bytes > len(data):
        raise ValueError(f'Invalid Mach-O load commands for FairPlay role: {role}')
    dependencies = []
    rpaths = []
    signature = False
    offset = 32
    end_commands = 32 + command_bytes
    for _ in range(count):
        command, size = struct.unpack_from('<II', data, offset)
        if size < 8 or size % 4 or offset + size > end_commands:
            raise ValueError(f'Invalid Mach-O load command for FairPlay role: {role}')
        if command in DYLIB_COMMANDS:
            value = _command(data, offset, command)
            if value is None:
                raise ValueError(f'Invalid dylib command for FairPlay role: {role}')
            dependencies.append(value)
        elif command == LC_RPATH:
            value = _command(data, offset, command)
            if value is None or not _allowed_library(value + '/placeholder', (value,)):
                raise ValueError(f'Unsafe rpath for FairPlay role: {role}')
            rpaths.append(value)
        elif command == LC_ID_DYLIB:
            value = _command(data, offset, command)
            if value is None or 'PrivateFrameworks' in value:
                raise ValueError(f'Invalid install name for FairPlay role: {role}')
        elif command == LC_CODE_SIGNATURE:
            if size != 16:
                raise ValueError(f'Invalid code signature command for FairPlay role: {role}')
            data_offset, data_size = struct.unpack_from('<II', data, offset + 8)
            if data_size < 28 or data_offset < end_commands or data_offset + data_size > len(data):
                raise ValueError(f'Invalid embedded signature for FairPlay role: {role}')
            blob = data[data_offset:data_offset + data_size]
            super_magic, blob_size, count_blobs = struct.unpack_from('>III', blob)
            if (super_magic != 0xfade0cc0 or blob_size < 28 or blob_size > data_size or
                    data_size - blob_size >= 4096 or not 0 < count_blobs <= 64 or
                    12 + count_blobs * 8 > blob_size):
                raise ValueError(f'Invalid code signature SuperBlob for FairPlay role: {role}')
            code_directory = False
            for index in range(count_blobs):
                blob_type, blob_offset = struct.unpack_from('>II', blob, 12 + index * 8)
                if blob_offset < 12 + count_blobs * 8 or blob_offset + 8 > blob_size:
                    raise ValueError(f'Invalid code signature entry for FairPlay role: {role}')
                if blob_type == 0:
                    directory_magic, directory_size = struct.unpack_from('>II', blob, blob_offset)
                    if (directory_magic != 0xfade0c02 or directory_size < 8 or
                            blob_offset + directory_size > blob_size):
                        raise ValueError(f'Invalid CodeDirectory for FairPlay role: {role}')
                    code_directory = True
            if not code_directory:
                raise ValueError(f'Missing CodeDirectory for FairPlay role: {role}')
            signature = True
        offset += size
    if offset != end_commands or not signature:
        raise ValueError(f'Unsigned or malformed Mach-O for FairPlay role: {role}')
    for dependency in dependencies:
        if not _allowed_library(dependency, rpaths):
            raise ValueError(f'Unsupported dynamic dependency for FairPlay role {role}: {dependency}')
    markers = spec['markers'] + SCHEMA_ROLE_MARKERS.get((schema, role), ())
    missing = [marker.decode('ascii') for marker in markers if marker not in data]
    if missing:
        raise ValueError(
            f'FairPlay role lacks the pinned reference behavior marker: {role} ({", ".join(missing)})')
    return {'dependencies': dependencies, 'arm64e': spec['abi'] == 'arm64e'}


def load_suite(manifest_path):
    """Load a local build manifest without consulting the network."""
    manifest_path = Path(manifest_path)
    if manifest_path.is_symlink() or not manifest_path.is_file():
        raise ValueError('FairPlay suite manifest must be a regular file')
    if manifest_path.stat().st_size > MAX_MANIFEST:
        raise ValueError('FairPlay suite manifest is too large')
    try:
        manifest = json.loads(manifest_path.read_bytes(), object_pairs_hook=_unique_object)
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise ValueError('Invalid FairPlay suite manifest') from error
    if not isinstance(manifest, dict) or set(manifest) != {'schema', 'profile', 'reference', 'artifacts'}:
        raise ValueError('Invalid FairPlay suite manifest fields')
    if type(manifest['schema']) is not int:
        raise ValueError('Unsupported FairPlay suite schema or profile')
    _profile_spec(manifest['schema'], manifest['profile'])
    reference = manifest['reference']
    if not isinstance(reference, dict) or reference != {
            'repository': REFERENCE_REPOSITORY, 'commit': REFERENCE_COMMIT}:
        raise ValueError('FairPlay suite does not match the pinned reference implementation')
    schema = manifest['schema']
    roles = _roles_for_schema(schema)
    artifacts = manifest['artifacts']
    if not isinstance(artifacts, dict) or set(artifacts) != set(roles):
        raise ValueError('FairPlay suite artifact roles do not match its schema')
    root = manifest_path.parent
    loaded = {}
    for role in roles:
        spec = ROLES[role]
        item = artifacts[role]
        if not isinstance(item, dict) or set(item) != {'file', 'bytes', 'sha256'}:
            raise ValueError(f'Invalid FairPlay artifact record: {role}')
        path, info = _artifact_file(root, item['file'])
        size, digest = item['bytes'], item['sha256']
        if type(size) is not int or not 32 < size <= MAX_ARTIFACT:
            raise ValueError(f'Invalid FairPlay artifact size: {role}')
        if info.st_size != size:
            raise ValueError(f'FairPlay artifact size mismatch: {role}')
        if not isinstance(digest, str) or len(digest) != 64 or any(
                character not in '0123456789abcdef' for character in digest):
            raise ValueError(f'Invalid FairPlay artifact digest: {role}')
        data = path.read_bytes()
        if sha256(data) != digest:
            raise ValueError(f'FairPlay artifact digest mismatch: {role}')
        inspection = inspect_macho(data, role, schema)
        loaded[role] = {
            'file': item['file'],
            'bytes': size,
            'sha256': digest,
            'data': data,
            'path': spec['path'],
            'mode': spec['mode'],
            **inspection,
        }
    return {
        'schema': manifest['schema'],
        'profile': manifest['profile'],
        'reference': reference.copy(),
        'artifacts': loaded,
        'files': {ROLES[role]['path']: loaded[role]['data'] for role in roles},
    }


def _job(label, arguments, *, root=True, run=False, path_state=False):
    job = {
        'Label': label,
        'ProgramArguments': arguments,
        'RunAtLoad': run,
        'EnablePressuredExit': False,
        'ThrottleInterval': 2,
        'StandardOutPath': '/dev/null',
        'StandardErrorPath': '/dev/null',
    }
    if root:
        job['UserName'] = 'root'
    if path_state:
        job['KeepAlive'] = {'PathState': {MARKER: True}}
    return job


def expected_jobs():
    anisette = _job(
        'com.hakios.fairplay.anisette',
        ['/bin/sh', ENABLE_RUNTIME, ROLES['anisette']['runtime']],
        run=True,
        path_state=True)
    anisette.update(
        ProcessType='Adaptive',
        JetsamProperties={
            'ActiveSoftMemoryLimit': 48,
            'InactiveHardMemoryLimit': 32,
            'JetsamMemoryLimit': 48,
            'JetsamPriority': 100,
        })
    nac = _job(
        'com.hakios.fairplay.nac',
        ['/bin/sh', ENABLE_RUNTIME, ROLES['nac']['runtime'],
         '--state-dir', '/private/var/hakios_sapd/nac', '--port', '19836'],
        run=True,
        path_state=True)
    nac.update(
        ProcessType='Adaptive',
        JetsamProperties={
            'ActiveSoftMemoryLimit': 192,
            'InactiveHardMemoryLimit': 128,
            'JetsamMemoryLimit': 192,
            'JetsamPriority': 100,
        })
    return {ANISETTE_JOB: anisette, NAC_JOB: nac}


def _runtime_files(suite):
    files = dict(suite['files'])
    files[ENABLE_PATH] = ENABLE_SCRIPT
    return files


def _updated_inject(content, path, profile_spec, *, allow_upgrade=False):
    try:
        text = content.decode('utf8')
    except UnicodeDecodeError as error:
        raise ValueError('FairPlay injection configuration is not UTF-8') from error
    expected = {
        inject_path: line.rstrip('\n')
        for inject_path, line in profile_spec['inject_lines'].items()
    }
    managed = {
        inject_path
        for previous in PROFILE_SPECS.values()
        for inject_path in previous['inject_lines']
    }
    accepted = {inject_path: {line} for inject_path, line in expected.items()}
    if allow_upgrade:
        for (previous_schema, _), previous in PROFILE_SPECS.items():
            if previous_schema not in profile_spec['upgrade_schemas']:
                continue
            for inject_path, line in previous['inject_lines'].items():
                if inject_path in accepted:
                    accepted[inject_path].add(line.rstrip('\n'))

    source_lines = text.splitlines()
    for inject_path in managed:
        existing = [
            line for line in source_lines
            if line.split(maxsplit=1)[:1] == [inject_path]
        ]
        if inject_path not in accepted:
            if existing:
                raise ValueError('Conflicting FairPlay identity injection configuration')
            continue
        if len(existing) > 1 or (existing and existing[0] not in accepted[inject_path]):
            raise ValueError('Conflicting FairPlay identity injection configuration')

    lines = []
    for line in source_lines:
        fields = line.split(maxsplit=1)
        if not fields or fields[0] not in managed:
            lines.append(line)
    lines.extend(expected.values())
    result = ''.join(line + '\n' for line in lines).encode('utf8')
    if len(result) >= MAX_INJECT:
        raise ValueError(f'FairPlay {path} exceeds the XNU configuration buffer')
    return result


def _protected_jobs(jobs, profile_spec):
    validated = {}
    for path in profile_spec['protected_jobs']:
        spec = SYSTEM_JOBS[path]
        job = jobs.get(path)
        if not isinstance(job, dict) or job.get('Label') != spec['label']:
            raise ValueError(f'Missing protected launchd job: {spec["label"]}')
        arguments = job.get('ProgramArguments')
        if (not isinstance(arguments, list) or not arguments or
                arguments[0] != spec['executable'] or job.get('UserName') != 'mobile'):
            raise ValueError(f'Unexpected protected launchd job identity: {spec["label"]}')
        for other_path, other in jobs.items():
            if other_path != path and isinstance(other, dict) and other.get('Label') == spec['label']:
                raise ValueError(f'Duplicate protected launchd label: {spec["label"]}')
        properties = job.get('JetsamProperties', {})
        if not isinstance(properties, dict):
            raise ValueError(f'Invalid protected launchd memory properties: {spec["label"]}')
        validated[path] = (job, properties)
    return validated


def _system_job_updates(jobs, profile_spec):
    updates = {}
    for path, (job, properties) in _protected_jobs(jobs, profile_spec).items():
        merged = dict(properties)
        merged.update(SYSTEM_JOBS[path]['limits'])
        if merged != properties:
            replacement = copy.deepcopy(job)
            replacement['JetsamProperties'] = merged
            updates[path] = replacement
    return updates


def _verify_system_jobs(jobs, profile_spec):
    checked = _protected_jobs(jobs, profile_spec)
    for path, (_, properties) in checked.items():
        limits = SYSTEM_JOBS[path]['limits']
        if any(properties.get(key) != value for key, value in limits.items()):
            label = SYSTEM_JOBS[path]['label']
            raise ValueError(f'Protected launchd memory properties differ for {label}')


def _check_existing(path, expected):
    if path.is_symlink():
        raise ValueError(f'Conflicting non-regular FairPlay runtime path: {path.name}')
    if not path.exists():
        return
    if not path.is_file():
        raise ValueError(f'Conflicting non-regular FairPlay runtime path: {path.name}')
    if path.read_bytes() != expected:
        raise ValueError(f'Conflicting existing FairPlay runtime file: {path.name}')


def stage(tree, jobs, suite):
    """Install a validated suite into an auxiliary tree and launchd job map.

    Every conflict is checked before any file or job is changed.
    """
    if suite is None:
        return {}
    tree = Path(tree)
    profile_spec = _profile_spec(suite['schema'], suite['profile'])
    files = _runtime_files(suite)
    expected = expected_jobs()
    conf_path = tree / 'etc/inject.conf'
    if conf_path.is_symlink() or not conf_path.is_file():
        raise ValueError('FairPlay auxiliary image is missing etc/inject.conf')
    inject = _updated_inject(
        conf_path.read_bytes(), 'inject.conf', profile_spec,
        allow_upgrade=bool(profile_spec['upgrade_schemas']))
    system_updates = _system_job_updates(jobs, profile_spec)

    for relative, data in files.items():
        path = tree / relative
        _check_existing(path, data)
        parent = path.parent
        while parent != tree:
            if parent.is_symlink():
                raise ValueError(f'Symlink in FairPlay staging path: {relative}')
            parent = parent.parent
    for path, job in expected.items():
        if path in jobs and jobs[path] != job:
            raise ValueError(f'Conflicting FairPlay launchd job: {job["Label"]}')
        for other_path, other in jobs.items():
            if other_path != path and other.get('Label') == job['Label']:
                raise ValueError(f'Duplicate FairPlay launchd label: {job["Label"]}')

    for relative, data in files.items():
        path = tree / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        path.chmod(0o755 if relative.startswith('bin/') else 0o644)
    conf_path.write_bytes(inject)
    jobs.update(expected)
    jobs.update(system_updates)
    return metadata(suite)


def metadata(suite):
    if suite is None:
        return None
    files = _runtime_files(suite)
    return {
        'schema': suite['schema'],
        'profile': suite['profile'],
        'reference_commit': REFERENCE_COMMIT,
        'files': {path: sha256(data) for path, data in sorted(files.items())},
    }


def _check_metadata(value):
    if not isinstance(value, dict) or set(value) != {
            'schema', 'profile', 'reference_commit', 'files'}:
        raise ValueError('Invalid packaged FairPlay metadata')
    if type(value['schema']) is not int or value['reference_commit'] != REFERENCE_COMMIT:
        raise ValueError('Unsupported packaged FairPlay metadata')
    profile_spec = _profile_spec(value['schema'], value['profile'])
    files = value['files']
    roles = _roles_for_schema(value['schema'])
    required = {ROLES[role]['path'] for role in roles} | {ENABLE_PATH}
    if not isinstance(files, dict) or set(files) != required:
        raise ValueError('Packaged FairPlay file list is incomplete')
    for digest in files.values():
        if not isinstance(digest, str) or len(digest) != 64 or any(
                character not in '0123456789abcdef' for character in digest):
            raise ValueError('Invalid digest in packaged FairPlay metadata')
    return profile_spec


def verify_tree(tree, jobs, value):
    """Verify staged files and jobs, used by payload audit with an APFS reader."""
    return _verify_tree(Path(tree), jobs, value)


def _verify_tree(tree, jobs, value):
    profile_spec = _check_metadata(value)
    for relative, digest in value['files'].items():
        path = tree / relative
        if path.is_symlink() or not path.is_file() or sha256(path.read_bytes()) != digest:
            raise ValueError(f'Packaged FairPlay file differs from its manifest: {relative}')
    conf = tree / 'etc/inject.conf'
    if not conf.is_file():
        raise ValueError('Packaged FairPlay injection configuration is missing')
    current_conf = conf.read_bytes()
    expected_conf = _updated_inject(
        current_conf, 'etc/inject.conf', profile_spec)
    if expected_conf != current_conf:
        raise ValueError('Packaged FairPlay injection configuration differs')
    expected = expected_jobs()
    for path, job in expected.items():
        if jobs.get(path) != job:
            raise ValueError(f'Packaged FairPlay launchd job differs from staged {job["Label"]}')
    for path, job in jobs.items():
        if path not in expected and job.get('Label') in {
                item['Label'] for item in expected.values()}:
            raise ValueError(f'Duplicate packaged FairPlay launchd job: {job["Label"]}')
    _verify_system_jobs(jobs, profile_spec)
    return {
        'profile': value['profile'],
        'reference_commit': REFERENCE_COMMIT,
        'artifacts': sorted(path for path in value['files'] if path != ENABLE_PATH),
        'jobs': sorted(job['Label'] for job in expected.values()),
        'protected_jobs': sorted(
            SYSTEM_JOBS[path]['label'] for path in profile_spec['protected_jobs']),
    }


def verify_aux(volume, read_file, jobs, value):
    """Adapt verify_tree to the offline APFS helper used by payload audit."""
    return _verify_tree(VolumePath(volume, read_file, ''), jobs, value)


class VolumePath:
    """Minimal read-only Path facade for packaged auxiliary-volume audit."""

    def __init__(self, volume, read_file, relative):
        self.volume = volume
        self.read_file = read_file
        self.relative = str(relative)

    def __truediv__(self, relative):
        return VolumePath(self.volume, self.read_file, f'{self.relative}/{relative}')

    @property
    def name(self):
        return self.relative.rsplit('/', 1)[-1]

    def is_symlink(self):
        return False

    def is_file(self):
        entry = self.volume.lookup('/' + self.relative.lstrip('/'))
        return bool(entry and self.volume.inode(entry[0]).is_reg)

    def read_bytes(self):
        return self.read_file(self.volume, self.relative)


def create_manifest(directory, output):
    """Describe a local reference build after validating all current artifacts."""
    directory = Path(directory)
    output = Path(output)
    manifest_root = output.parent.resolve()
    resolved_directory = directory.resolve()
    if not resolved_directory.is_relative_to(manifest_root):
        raise ValueError('FairPlay build outputs must be below the manifest directory')
    artifacts = {}
    for role in _roles_for_schema(SCHEMA):
        spec = ROLES[role]
        path, info = _artifact_file(directory, spec['name'])
        data = path.read_bytes()
        if not 32 < len(data) <= MAX_ARTIFACT:
            raise ValueError(f'Invalid FairPlay artifact size: {role}')
        inspect_macho(data, role, SCHEMA)
        artifacts[role] = {
            'file': path.resolve().relative_to(manifest_root).as_posix(),
            'bytes': len(data),
            'sha256': sha256(data),
        }
    manifest = {
        'schema': SCHEMA,
        'profile': PROFILE,
        'reference': {'repository': REFERENCE_REPOSITORY, 'commit': REFERENCE_COMMIT},
        'artifacts': artifacts,
    }
    output.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf8')
    return load_suite(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    make = commands.add_parser('manifest', help='validate local build outputs and write a suite manifest')
    make.add_argument('directory', type=Path, help='directory with the five compiled reference tools')
    make.add_argument('output', type=Path, help='suite.json to create')
    check = commands.add_parser('check', help='validate a suite manifest without staging it')
    check.add_argument('manifest', type=Path)
    args = parser.parse_args()
    try:
        suite = create_manifest(args.directory, args.output) if args.command == 'manifest' \
            else load_suite(args.manifest)
    except ValueError as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(metadata(suite), indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
