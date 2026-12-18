#!/usr/bin/env python3
"""Compare the packaged UFS System against the mapped 23G90 input trees."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import os
from pathlib import Path
import plistlib
import stat
import sys

BOARD = Path(__file__).resolve().parents[1]
COMMON = BOARD.parents[1] / 'ios26-work/common-ace6'
sys.path[:0] = [str(BOARD), str(COMMON / 'tools/apfs')]
from apfs import Container, ROOT_DIR_INO_NUM, pick_volume, walk
from system_resources import CACHE_PATH, JOB_PATHS, WALLPAPER_DEFAULT, system_entries


def category(entry):
    path = entry.path
    parts = path.split('/')
    if any(part.endswith('.lproj') for part in parts) or path.endswith(('.loctable', '.strings', '.stringsdict')):
        return 'localization'
    if '/LinguisticData/' in path:
        return 'dictionaries'
    if path.endswith('.metallib'):
        return 'metal_libraries'
    if any(part.endswith(('.mlmodelc', '.mlpackage', '.espresso.net')) for part in parts):
        return 'models'
    if path.endswith(('.caf', '.m4a', '.mp3', '.mov', '.mp4', '.heic', '.heics', '.wav', '.aiff', '.aa')):
        return 'media'
    if path.startswith(CACHE_PATH + '/'):
        return 'dyld_cache'
    if path.startswith('private/preboot/'):
        return 'cryptex'
    if path.startswith('Applications/'):
        return 'applications'
    if any(part.endswith('.framework') for part in parts):
        return 'frameworks'
    return 'other'


def file_hash(path):
    with path.open('rb') as fp:
        return hashlib.file_digest(fp, 'sha256').hexdigest()


def inventory(path):
    container = Container(path)
    try:
        volume = pick_volume(container, 'System')
        entries = {name[1:]: (fid, dtype) for name, _, fid, dtype in walk(volume, ROOT_DIR_INO_NUM)}
        return container, volume, entries
    except BaseException:
        container.close()
        raise


def compare(expected, old, new=None):
    old_container, _, old_paths = inventory(old)
    old_container.close()
    counts = defaultdict(Counter)
    examples = defaultdict(list)
    types = {'dir': 4, 'file': 8, 'link': 10}
    problems = []
    manifest = hashlib.sha256()
    volume = current = None
    if new:
        container, volume, current = inventory(new)
    try:
        for entry in expected:
            group = category(entry)
            totals = counts[group]
            totals[entry.kind + 's'] += 1
            dtype = types[entry.kind]
            if entry.kind == 'file':
                totals['file_bytes'] += entry.size
            if old_paths.get(entry.path, (None, None))[1] != dtype:
                totals['old_missing_' + entry.kind + 's'] += 1
                if entry.kind == 'file':
                    totals['old_missing_file_bytes'] += entry.size
                if len(examples[group]) < 8:
                    examples[group].append(entry.path)
            if current is None:
                continue
            found = current.get(entry.path)
            if not found or found[1] != dtype:
                problems.append(f'Missing {entry.kind} /{entry.path}')
                continue
            node = volume.inode(found[0])
            if stat.S_IMODE(node.mode) != entry.mode:
                problems.append(f'Unexpected permissions /{entry.path}')
            value = None
            if entry.kind == 'link':
                value = os.fsdecode(node.contents())
                if value != entry.target:
                    problems.append(f'Unexpected link target /{entry.path}: {value}')
            if entry.kind == 'file':
                content = node.contents()
                value = hashlib.sha256(content).hexdigest()
                if entry.path == WALLPAPER_DEFAULT:
                    original = plistlib.loads(entry.source.read_bytes())
                    configured = plistlib.loads(content)
                    if (not configured.pop('default', None) or
                            configured != {key: item for key, item in original.items() if key != 'default'}):
                        problems.append(f'Unexpected wallpaper configuration /{entry.path}')
                elif node.size != entry.size or value != file_hash(entry.source):
                    problems.append(f'Content differs /{entry.path}')
            manifest.update((json.dumps([entry.path, entry.kind, entry.mode, value]) + '\n').encode())
            totals['new_verified_' + entry.kind + 's'] += 1
    finally:
        if new:
            container.close()
    return dict(categories=counts, old_missing_examples=examples, boot_adaptations=[*JOB_PATHS,
                'sbin/launchd -> sbin/launchd.darwin (stock binary)', WALLPAPER_DEFAULT],
                build='23G90', expected_entries=len(expected), new_resource_manifest_sha256=manifest.hexdigest()
                if new else None, problems=problems)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ios', type=Path)
    parser.add_argument('old_system', type=Path)
    parser.add_argument('--system', type=Path)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    ios = args.ios.resolve()
    version = ios / 'rootfs/System/Library/CoreServices/SystemVersion.plist'
    if plistlib.loads(version.read_bytes())['ProductBuildVersion'] != '23G90':
        raise SystemExit('Expected a 23G90 input tree')
    report = compare(list(system_entries(ios)), args.old_system, args.system)
    if args.system:
        report.update(system_bytes=args.system.stat().st_size, system_sha256=file_hash(args.system))
    args.report.write_text(json.dumps(report, indent=2) + '\n')
    if report['problems']:
        raise SystemExit(f"Resource audit found {len(report['problems'])} differences. See {args.report}")
    print(f"Audited {report['expected_entries']} 23G90 entries. See {args.report}")


if __name__ == '__main__':
    main()
