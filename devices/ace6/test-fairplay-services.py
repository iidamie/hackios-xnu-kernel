#!/usr/bin/env python3
"""Host regression for the opt-in on-device FairPlay identity bundle."""

import copy
import json
import os
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import tempfile


BOARD = Path(__file__).resolve().parent
F = runpy.run_path(str(BOARD / 'fairplay_services.py'))
ROLES = F['ROLES']


def padded(value):
    return value + b'\0' * (-len(value) % 8)


def string_command(command, name, header):
    raw = name.encode('ascii') + b'\0'
    size = header + len(raw)
    size += -size % 8
    if header == 24:
        result = struct.pack('<6I', command, size, 24, 2, 0, 0)
    else:
        result = struct.pack('<3I', command, size, header)
    return result + raw + b'\0' * (size - header - len(raw))


def macho(role, *, schema=None, abi=None,
          dependency='/System/Library/Frameworks/Foundation.framework/Foundation',
          signed=True, markers=None, filetype=None):
    schema = F['SCHEMA'] if schema is None else schema
    spec = ROLES[role]
    abi = abi or spec['abi']
    if abi == 'arm64e':
        subtype = 0x80000002
    else:
        subtype = 0
    commands = []
    if spec['kind'] == F['MH_DYLIB']:
        commands.append(string_command(F['LC_ID_DYLIB'], f"/{role}/lib/{spec['name']}", 24))
    if dependency:
        commands.append(string_command(F['LC_LOAD_DYLIB'], dependency, 24))
    command_bytes = sum(len(item) for item in commands)
    if signed:
        command_bytes += 16
    prefix = struct.pack(
        '<8I', F['MACH_MAGIC'], F['CPU_ARM64'], subtype, filetype or spec['kind'],
        len(commands) + int(signed), command_bytes, 0, 0)
    size = len(prefix) + command_bytes
    data_offset = (size + 15) & ~15
    if signed:
        commands.append(struct.pack('<4I', F['LC_CODE_SIGNATURE'], 16, data_offset, 28))
    body = prefix + b''.join(commands)
    image = body + b'\0' * (data_offset - len(body))
    if signed:
        image += struct.pack('>III', 0xfade0cc0, 28, 1)
        image += struct.pack('>II', 0, 20)
        image += struct.pack('>II', 0xfade0c02, 8)
    default_markers = spec['markers'] + F['SCHEMA_ROLE_MARKERS'].get((schema, role), ())
    for marker in markers if markers is not None else default_markers:
        image += marker + b'\0'
    return image


def write_suite(directory, *, schema=None, changes=None):
    changes = changes or {}
    schema = F['SCHEMA'] if schema is None else schema
    directory.mkdir(parents=True, exist_ok=True)
    artifacts = {}
    for role in F['ROLE_SETS'][schema]:
        spec = ROLES[role]
        options = changes.get(role, {})
        data = options.get('data', macho(role, schema=schema))
        path = directory / spec['name']
        path.write_bytes(data)
        artifacts[role] = {
            'file': spec['name'],
            'bytes': len(data),
            'sha256': F['sha256'](data),
        }
    manifest = {
        'schema': schema,
        'profile': {
            F['LEGACY_SCHEMA']: F['LEGACY_PROFILE'],
            F['IDS_SCHEMA']: F['IDS_PROFILE'],
            F['SCHEMA']: F['PROFILE'],
        }[schema],
        'reference': {
            'repository': F['REFERENCE_REPOSITORY'],
            'commit': F['REFERENCE_COMMIT'],
        },
        'artifacts': artifacts,
    }
    manifest.update(changes.get('manifest', {}))
    output = directory / 'suite.json'
    output.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf8')
    return output


def system_jobs():
    jobs = {}
    for path, spec in F['SYSTEM_JOBS'].items():
        job = {
            'Label': spec['label'],
            'ProgramArguments': [spec['executable']],
            'UserName': 'mobile',
        }
        if spec['label'] == 'com.apple.imagent':
            job['JetsamProperties'] = {'JetsamMemoryLimit': 3000}
        jobs[path] = job
    return jobs


def rejects(operation, message):
    try:
        operation()
    except ValueError as error:
        if message not in str(error):
            raise
        return
    raise AssertionError(f'Expected rejection: {message}')


def check_bad_inputs(work):
    base = work / 'valid'
    manifest = write_suite(base)
    F['load_suite'](manifest)
    for role, options, message in (
        ('anisette', {'abi': 'arm64'}, 'not arm64e PAC ABI'),
        ('anisette', {'filetype': F['MH_DYLIB']}, 'Unexpected Mach-O file type'),
        ('nac', {'abi': 'arm64e'}, 'must use non-PAC arm64'),
        ('identity',
         {'dependency': '/System/Library/PrivateFrameworks/AuthKit.framework/AuthKit'},
         'Unsupported dynamic dependency'),
        ('fpdec', {'abi': 'arm64'}, 'not arm64e PAC ABI'),
        ('installer', {'abi': 'arm64'}, 'not arm64e PAC ABI'),
        ('inside', {'signed': False}, 'Unsigned or malformed Mach-O'),
    ):
        if role == 'inside':
            bad = work / 'unsigned-identity'
            data = macho('identity', signed=False)
            write_suite(bad, changes={'identity': {'data': data}})
            loaded = bad / 'suite.json'
            rejects(lambda: F['load_suite'](loaded), message)
        else:
            bad = work / ('bad-' + role)
            data = macho(role, **options)
            write_suite(bad, changes={role: {'data': data}})
            loaded = bad / 'suite.json'
            rejects(lambda: F['load_suite'](loaded), message)

    bad = work / 'marker'
    write_suite(bad, changes={'nac': {'data': macho('nac', markers=(b'nac-sign',))}})
    rejects(lambda: F['load_suite'](bad / 'suite.json'), 'behavior marker')

    bad = work / 'missing-fpdec'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    del record['artifacts']['fpdec']
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'artifact roles do not match')

    bad = work / 'missing-installer'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    del record['artifacts']['installer']
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'artifact roles do not match')

    bad = work / 'legacy-five-roles'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    record['schema'] = F['LEGACY_SCHEMA']
    record['profile'] = F['LEGACY_PROFILE']
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'artifact roles do not match')

    bad = work / 'digest'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    record['artifacts']['anisette']['sha256'] = '0' * 64
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'digest mismatch')

    bad = work / 'size'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    record['artifacts']['anisette']['bytes'] += 1
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'size mismatch')

    bad = work / 'reference'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    record['reference']['commit'] = '0' * 40
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'pinned reference implementation')

    bad = work / 'traversal'
    loaded = write_suite(bad)
    record = json.loads(loaded.read_text())
    record['artifacts']['anisette']['file'] = '../escape'
    loaded.write_text(json.dumps(record))
    rejects(lambda: F['load_suite'](loaded), 'Unsafe FairPlay artifact path')

    bad = work / 'duplicate'
    loaded = write_suite(bad)
    loaded.write_text(loaded.read_text().replace(
        f'"schema": {F["SCHEMA"]},', f'"schema": {F["SCHEMA"]}, "schema": {F["SCHEMA"]},', 1))
    rejects(lambda: F['load_suite'](loaded), 'Duplicate FairPlay manifest key')

    bad = work / 'symlink'
    loaded = write_suite(bad)
    original = bad / 'redwood_nacd'
    target = work / 'target'
    target.write_bytes(original.read_bytes())
    try:
        original.unlink()
        original.symlink_to(target)
    except OSError:
        pass
    else:
        rejects(lambda: F['load_suite'](loaded), 'Symlink in FairPlay artifact path')


def check_stage(work, suite):
    tree = work / 'tree'
    (tree / 'etc').mkdir(parents=True)
    original_conf = b'/hakios/lib/libhakios26.dylib backboardd\n'
    (tree / 'etc/inject.conf').write_bytes(original_conf)
    jobs = system_jobs()
    jobs['/System/Library/LaunchDaemons/com.apple.apsd.plist'] = {
        'Label': 'com.apple.apsd', 'MachServices': {'com.apple.apsd': True}}
    original_jobs = copy.deepcopy(jobs)
    summary = F['stage'](tree, jobs, suite)

    assert jobs.keys() == original_jobs.keys() | F['expected_jobs']().keys()
    assert original_jobs['/System/Library/LaunchDaemons/com.apple.apsd.plist'] == \
        jobs['/System/Library/LaunchDaemons/com.apple.apsd.plist']
    assert jobs[F['ANISETTE_JOB']]['KeepAlive'] == {
        'PathState': {'/private/var/hakios_sapd/anisette_url.txt': True}}
    assert jobs[F['NAC_JOB']]['KeepAlive'] == jobs[F['ANISETTE_JOB']]['KeepAlive']
    assert jobs[F['ANISETTE_JOB']]['RunAtLoad'] is True
    assert jobs[F['NAC_JOB']]['RunAtLoad'] is True
    assert jobs[F['ANISETTE_JOB']]['ProgramArguments'][:3] == [
        '/bin/sh', F['ENABLE_RUNTIME'], F['ROLES']['anisette']['runtime']]
    assert jobs[F['NAC_JOB']]['ProgramArguments'][3:] == [
        '--state-dir', '/private/var/hakios_sapd/nac', '--port', '19836']
    for path, spec in F['SYSTEM_JOBS'].items():
        properties = jobs[path]['JetsamProperties']
        for key, value in spec['limits'].items():
            assert properties[key] == value
    assert jobs['/System/Library/LaunchDaemons/com.apple.imagent.plist'][
        'JetsamProperties']['JetsamMemoryLimit'] == 3000

    conf = (tree / 'etc/inject.conf').read_text()
    assert original_conf.decode() in conf
    assert conf.count(F['INJECT_PATH']) == 1
    line = next(item for item in conf.splitlines() if item.startswith(F['INJECT_PATH']))
    assert line.split() == [F['INJECT_PATH'], *F['INJECT_TARGETS']]
    assert 'appstored' in line and 'installd' not in line
    installer_line = next(
        item for item in conf.splitlines()
        if item.startswith(F['INSTALLER_INJECT_PATH']))
    assert installer_line.split() == [
        F['INSTALLER_INJECT_PATH'], *F['INSTALLER_INJECT_TARGETS']]
    for relative, data in F['_runtime_files'](suite).items():
        assert (tree / relative).read_bytes() == data
    script = (tree / F['ENABLE_PATH']).read_text()
    assert F['LOOPBACK_URL'] in script and 'anisette_url.$$' in script
    assert 'chmod 644 "$temporary"' in script
    assert 'if [ -L "$state" ]' in script and 'exec "$@"' in script
    if os.name != 'nt':
        assert (tree / F['ROLES']['anisette']['path']).stat().st_mode & 0o777 == 0o755
        assert (tree / F['ROLES']['identity']['path']).stat().st_mode & 0o777 == 0o644
        if Path('/bin/sh').exists():
            local = work / 'bootstrap'
            local.mkdir()
            var = local / 'var'
            var.mkdir()
            victim = local / 'victim'
            victim.write_bytes(b'keep\n')
            state = var / 'hakios_sapd'
            state.mkdir()
            state.chmod(0o700)
            (state / 'anisette_url.txt').symlink_to(victim)
            bootstrap = local / 'enable'
            bootstrap.write_bytes(F['ENABLE_SCRIPT'].replace(
                b'/private/var', os.fsencode(var)))
            bootstrap.chmod(0o755)
            marker = state / 'anisette_url.txt'
            rejected = subprocess.run([str(bootstrap), '/bin/true'], check=False)
            assert rejected.returncode != 0
            assert marker.is_symlink() and victim.read_bytes() == b'keep\n'
            marker.unlink()
            marker.write_text('https://manual.invalid/\n')
            marker.chmod(0o600)
            subprocess.run([str(bootstrap), '/bin/true'], check=True)
            assert marker.is_file() and not marker.is_symlink()
            assert marker.read_text() == F['LOOPBACK_URL'] + '\n'
            assert marker.stat().st_mode & 0o777 == 0o644
            assert state.stat().st_mode & 0o777 == 0o755
            assert victim.read_bytes() == b'keep\n'
    report = F['verify_tree'](tree, jobs, summary)
    assert report['profile'] == F['PROFILE']
    assert len(report['artifacts']) == 5 and len(report['jobs']) == 2
    assert len(report['protected_jobs']) == len(F['SYSTEM_JOBS'])

    class Inode:
        is_reg = True

        def __init__(self, data):
            self.data = data

        def contents(self):
            return self.data

    image = {
        '/' + path.relative_to(tree).as_posix(): path.read_bytes()
        for path in tree.rglob('*') if path.is_file()
    }

    class Volume:
        def lookup(self, path):
            return (path,) if path in image else None

        def inode(self, key):
            return Inode(image[key])

    def read(volume, path):
        entry = volume.lookup('/' + path.lstrip('/'))
        return volume.inode(entry[0]).contents()

    assert F['verify_aux'](Volume(), read, jobs, summary) == report

    before_jobs = copy.deepcopy(jobs)
    before_conf = (tree / 'etc/inject.conf').read_bytes()
    assert F['stage'](tree, jobs, suite) == summary
    assert jobs == before_jobs and (tree / 'etc/inject.conf').read_bytes() == before_conf

    conflict_tree = work / 'conflict-tree'
    (conflict_tree / 'etc').mkdir(parents=True)
    (conflict_tree / 'etc/inject.conf').write_bytes(original_conf)
    conflict_jobs = copy.deepcopy(original_jobs)
    conflict_jobs['/test/fairplay.plist'] = {'Label': 'com.hakios.fairplay.nac'}
    snapshot = list(conflict_tree.rglob('*'))
    rejects(lambda: F['stage'](conflict_tree, conflict_jobs, suite), 'Duplicate FairPlay launchd label')
    assert list(conflict_tree.rglob('*')) == snapshot and conflict_jobs.keys() == original_jobs.keys() | {
        '/test/fairplay.plist'}

    bad_inject = work / 'bad-inject'
    (bad_inject / 'etc').mkdir(parents=True)
    (bad_inject / 'etc/inject.conf').write_text(
        f'{F["INJECT_PATH"]} appstored\n', encoding='utf8')
    rejects(lambda: F['stage'](bad_inject, original_jobs.copy(), suite),
            'Conflicting FairPlay identity injection')

    duplicate_inject = work / 'duplicate-inject'
    (duplicate_inject / 'etc').mkdir(parents=True)
    (duplicate_inject / 'etc/inject.conf').write_text(
        F['STORE_INJECT_LINE'] * 2, encoding='utf8')
    rejects(lambda: F['stage'](duplicate_inject, original_jobs.copy(), suite),
            'Conflicting FairPlay identity injection')

    bad_install_target = work / 'bad-install-target'
    (bad_install_target / 'etc').mkdir(parents=True)
    (bad_install_target / 'etc/inject.conf').write_text(
        F['STORE_INJECT_LINE'] + F['INSTALLER_INJECT_PATH'] + ' appstored\n',
        encoding='utf8')
    rejects(lambda: F['stage'](bad_install_target, original_jobs.copy(), suite),
            'Conflicting FairPlay identity injection')

    oversized = work / 'oversized'
    (oversized / 'etc').mkdir(parents=True)
    (oversized / 'etc/inject.conf').write_bytes(b'x' * (F['MAX_INJECT'] - 1))
    rejects(lambda: F['stage'](oversized, original_jobs.copy(), suite),
            'exceeds the XNU configuration buffer')

    dangling = work / 'dangling'
    (dangling / 'etc').mkdir(parents=True)
    (dangling / 'etc/inject.conf').write_bytes(original_conf)
    runtime = dangling / F['ROLES']['identity']['path']
    runtime.parent.mkdir(parents=True)
    target = work / 'never-write'
    try:
        runtime.symlink_to(target)
    except OSError:
        pass
    else:
        dangling_jobs = original_jobs.copy()
        rejects(lambda: F['stage'](dangling, dangling_jobs, suite),
                'Conflicting non-regular FairPlay runtime path')
        assert not target.exists() and dangling_jobs == original_jobs

    changed = work / 'changed'
    shutil.copytree(tree, changed)
    target = changed / F['ROLES']['anisette']['path']
    target.write_bytes(target.read_bytes() + b'changed')
    rejects(lambda: F['verify_tree'](changed, jobs, summary), 'differs from its manifest')

    wrong_job = copy.deepcopy(jobs)
    wrong_job[F['NAC_JOB']]['RunAtLoad'] = False
    rejects(lambda: F['verify_tree'](tree, wrong_job, summary), 'launchd job differs')

    wrong_limits = copy.deepcopy(jobs)
    wrong_limits[
        '/System/Library/LaunchDaemons/com.apple.identityservicesd.plist'
    ]['JetsamProperties']['ActiveSoftMemoryLimit'] = 95
    rejects(
        lambda: F['verify_tree'](tree, wrong_limits, summary),
        'Protected launchd memory properties differ')

    wrong_metadata = copy.deepcopy(summary)
    wrong_metadata['reference_commit'] = '0' * 40
    rejects(lambda: F['verify_tree'](tree, jobs, wrong_metadata), 'Unsupported packaged FairPlay')


def check_profile_and_job_protection(work, suite):
    base_conf = b'/hakios/lib/libhakios26.dylib backboardd\n'

    def make_tree(name, conf=base_conf):
        tree = work / name
        (tree / 'etc').mkdir(parents=True)
        (tree / 'etc/inject.conf').write_bytes(conf)
        return tree

    missing = make_tree('missing-ids-job')
    missing_jobs = system_jobs()
    del missing_jobs['/System/Library/LaunchDaemons/com.apple.identityservicesd.plist']
    missing_snapshot = copy.deepcopy(missing_jobs)
    rejects(
        lambda: F['stage'](missing, missing_jobs, suite),
        'Missing protected launchd job: com.apple.identityservicesd')
    assert missing_jobs == missing_snapshot
    assert set(missing.rglob('*')) == {missing / 'etc', missing / 'etc/inject.conf'}

    changed = make_tree('changed-ids-executable')
    changed_jobs = system_jobs()
    changed_jobs[
        '/System/Library/LaunchDaemons/com.apple.identityservicesd.plist'
    ]['ProgramArguments'][0] += '.unexpected'
    changed_snapshot = copy.deepcopy(changed_jobs)
    rejects(
        lambda: F['stage'](changed, changed_jobs, suite),
        'Unexpected protected launchd job identity: com.apple.identityservicesd')
    assert changed_jobs == changed_snapshot
    assert (changed / 'etc/inject.conf').read_bytes() == base_conf

    duplicate = make_tree('duplicate-ids-job')
    duplicate_jobs = system_jobs()
    duplicate_jobs['/test/identityservicesd.plist'] = {
        'Label': 'com.apple.identityservicesd'}
    duplicate_snapshot = copy.deepcopy(duplicate_jobs)
    rejects(
        lambda: F['stage'](duplicate, duplicate_jobs, suite),
        'Duplicate protected launchd label: com.apple.identityservicesd')
    assert duplicate_jobs == duplicate_snapshot

    invalid = make_tree('invalid-ids-jetsam')
    invalid_jobs = system_jobs()
    invalid_jobs[
        '/System/Library/LaunchDaemons/com.apple.identityservicesd.plist'
    ]['JetsamProperties'] = ['invalid']
    rejects(
        lambda: F['stage'](invalid, invalid_jobs, suite),
        'Invalid protected launchd memory properties: com.apple.identityservicesd')

    upgrade = make_tree(
        'upgrade-identity-apns', F['LEGACY_INJECT_LINE'].encode('ascii'))
    upgrade_jobs = system_jobs()
    upgrade_summary = F['stage'](upgrade, upgrade_jobs, suite)
    assert upgrade_summary['profile'] == F['PROFILE']
    assert (upgrade / 'etc/inject.conf').read_text() == \
        F['STORE_INJECT_LINE'] + F['INSTALLER_INJECT_LINE']
    assert F['verify_tree'](upgrade, upgrade_jobs, upgrade_summary)['profile'] == F['PROFILE']

    downgrade = make_tree(
        'downgrade-rejected', F['INJECT_LINE'].encode('ascii'))
    downgrade_jobs = system_jobs()
    legacy_manifest = write_suite(
        work / 'legacy-suite',
        schema=F['LEGACY_SCHEMA'])
    legacy_suite = F['load_suite'](legacy_manifest)
    rejects(
        lambda: F['stage'](downgrade, downgrade_jobs, legacy_suite),
        'Conflicting FairPlay identity injection')
    assert downgrade_jobs == system_jobs()

    legacy_tree = make_tree('legacy-profile')
    legacy_jobs = system_jobs()
    legacy_summary = F['stage'](legacy_tree, legacy_jobs, legacy_suite)
    assert legacy_summary['schema'] == F['LEGACY_SCHEMA']
    assert legacy_summary['profile'] == F['LEGACY_PROFILE']
    assert (legacy_tree / 'etc/inject.conf').read_text().splitlines()[-1] == \
        F['LEGACY_INJECT_LINE'].rstrip('\n')
    assert legacy_jobs == system_jobs() | F['expected_jobs']()
    legacy_report = F['verify_tree'](legacy_tree, legacy_jobs, legacy_summary)
    assert legacy_report['profile'] == F['LEGACY_PROFILE']
    assert legacy_report['protected_jobs'] == []
    assert len(legacy_report['artifacts']) == 3

    ids_suite = F['load_suite'](write_suite(
        work / 'ids-suite', schema=F['IDS_SCHEMA']))
    ids_tree = make_tree('ids-profile')
    ids_jobs = system_jobs()
    ids_summary = F['stage'](ids_tree, ids_jobs, ids_suite)
    assert ids_summary['schema'] == F['IDS_SCHEMA']
    assert (ids_tree / 'etc/inject.conf').read_bytes() == \
        b'/hakios/lib/libhakios26.dylib backboardd\n' + F['IDS_INJECT_LINE'].encode()
    assert len(F['verify_tree'](ids_tree, ids_jobs, ids_summary)['artifacts']) == 3

    ids_upgrade = make_tree(
        'upgrade-ids-to-appstore', F['IDS_INJECT_LINE'].encode('ascii'))
    ids_upgrade_jobs = system_jobs()
    F['stage'](ids_upgrade, ids_upgrade_jobs, suite)
    assert (ids_upgrade / 'etc/inject.conf').read_text() == \
        F['STORE_INJECT_LINE'] + F['INSTALLER_INJECT_LINE']

    ids_downgrade = make_tree(
        'downgrade-appstore-to-ids', (F['STORE_INJECT_LINE'] +
                                     F['INSTALLER_INJECT_LINE']).encode('ascii'))
    rejects(
        lambda: F['stage'](ids_downgrade, system_jobs(), ids_suite),
        'Conflicting FairPlay identity injection')

    missing_target = work / 'missing-identity-injection'
    shutil.copytree(upgrade, missing_target)
    conf = missing_target / 'etc/inject.conf'
    conf.write_bytes(conf.read_bytes().replace(b' identityservicesd', b''))
    rejects(
        lambda: F['verify_tree'](missing_target, upgrade_jobs, upgrade_summary),
        'Conflicting FairPlay identity injection')

    unsupported = write_suite(
        work / 'unsupported-profile',
        changes={'manifest': {'profile': 'unknown-profile'}})
    rejects(lambda: F['load_suite'](unsupported), 'Unsupported FairPlay suite schema or profile')


def check_manifest_cli(work):
    artifacts = work / 'compiled'
    artifacts.mkdir()
    for role, spec in ROLES.items():
        (artifacts / spec['name']).write_bytes(macho(role))
    output = work / 'made.json'
    suite = F['create_manifest'](artifacts, output)
    assert set(suite['artifacts']) == set(F['ROLE_SETS'][F['SCHEMA']])
    assert json.loads(output.read_text())['reference']['commit'] == F['REFERENCE_COMMIT']


def main():
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        check_bad_inputs(work)
        suite = F['load_suite'](write_suite(work / 'suite'))
        check_stage(work, suite)
        check_profile_and_job_protection(work, suite)
        check_manifest_cli(work)
    print('FairPlay suite validation, atomic staging, audit and negative cases passed')


if __name__ == '__main__':
    main()
