#!/usr/bin/env python3
"""Build a private PLQ110 SSC registry bundle from files captured on the target."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import struct
import tarfile


PERSIST = 'mnt/vendor/persist/sensors/registry'
VENDOR = 'vendor/etc/sensors'
ODM = 'odm/etc/sensor/config'
RFS_HLOS = 'mnt/vendor/persist/hlos_rfs/shared/sensors'
RFS_WRITE = 'mnt/vendor/persist/rfs/msm/adsp/sensors/registry/registry'
SOC_FIELDS = {'hw_platform', 'platform_subtype', 'platform_subtype_id', 'platform_version', 'soc_id', 'revision'}


def read_archive(path, allowed):
    files = {}
    with tarfile.open(path, 'r:') as archive:
        for member in archive:
            name = PurePosixPath(member.name)
            if (member.name != name.as_posix() or name.is_absolute() or '..' in name.parts or
                    not any(member.name == root or member.name.startswith(root + '/') for root in allowed)):
                raise ValueError(f'Unexpected SSC archive path {member.name!r}')
            if member.isdir():
                continue
            if not member.isfile() or member.name in files or member.size > 1 << 20:
                raise ValueError(f'Unsupported or duplicate SSC entry {member.name!r}')
            if not 0 <= member.mtime < 2**32:
                raise ValueError(f'Invalid SSC timestamp for {member.name!r}')
            files[member.name] = (archive.extractfile(member).read(), int(member.mtime))
    return files


def build(stock, manifest, odm, facts, rfs=None):
    capture = json.loads(manifest.read_text(encoding='utf-8-sig'))
    if capture['model'] != 'PLQ110' or hashlib.sha256(stock.read_bytes()).hexdigest() != capture['sha256']:
        raise ValueError('SSC archive does not match the PLQ110 capture manifest')
    files = read_archive(stock, (PERSIST, VENDOR))
    measured = {name: (len(data), hashlib.sha256(data).hexdigest()) for name, (data, _) in files.items()}
    expected = {entry['path']: (entry['bytes'], entry['sha256']) for entry in capture['files']}
    if len(expected) != len(capture['files']) or measured != expected:
        raise ValueError('SSC file digests differ from the source manifest')
    odm_files = read_archive(odm, (ODM,))
    if f'{ODM}/pakala_mtp_lsm6dsv_0.json' not in odm_files or f'{PERSIST}/registry/lsm6dsv_0' not in files:
        raise ValueError('Missing PLQ110 LSM6DSV data')
    files.update(odm_files)
    values = json.loads(facts.read_text(encoding='utf-8-sig'))
    if values.keys() != SOC_FIELDS or values['soc_id'].strip() != '618':
        raise ValueError('Missing or unmatched PLQ110 SoC fields')
    for field, value in values.items():
        value = value.encode('ascii')
        if not value.endswith(b'\n') or b'\x00' in value or len(value) > 64:
            raise ValueError(f'Invalid soc0 value for {field}')
        files[f'sys/devices/soc0/{field}'] = (value, 0)

    if rfs is not None:
        legacy = read_archive(rfs, (RFS_HLOS,))
        for name in ('sns_reg_config', 'config/json.lst'):
            if f'{RFS_HLOS}/{name}' not in legacy:
                raise ValueError(f'Missing ADSP RFS file {name}')
        files.update(legacy)
    dirs = {p.as_posix() for name in files for p in PurePosixPath(name).parents if p.parts}
    if rfs is not None:
        prefix = PurePosixPath(RFS_WRITE)
        dirs.update(p.as_posix() for p in (prefix, *prefix.parents) if p.parts)
    if dirs.intersection(files) or len(dirs) + len(files) > 1024:
        raise ValueError('Invalid SSC directory tree')
    archive = bytearray(struct.pack('<4sI', b'SSR1', len(dirs) + len(files)))
    for name in sorted(dirs.union(files)):
        path = ('/' + name).encode('ascii') + b'\x00'
        if len(path) > 256:
            raise ValueError(f'SSC path is too long {name!r}')
        data, modified = files.get(name, (b'', 0))
        archive += struct.pack('<4I', name in dirs, len(path), len(data), modified) + path + data
    if len(archive) > 4 << 20:
        raise ValueError('SSC registry exceeds the kernel bundle limit')
    return archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('stock', 'manifest', 'odm', 'soc0', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--rfs', type=Path, help='local PLQ110 ADSP hlos_rfs capture')
    args = parser.parse_args()
    bundle = build(args.stock, args.manifest, args.odm, args.soc0, args.rfs)
    args.output.write_bytes(bundle)
    print(f'{args.output}: {len(bundle)} bytes, sha256 {hashlib.sha256(bundle).hexdigest()}')


if __name__ == '__main__':
    main()
