#!/usr/bin/env python3
"""Compare PLQ110 XNU partition samples or a UFS root boot with Android readback."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
from types import SimpleNamespace
import zlib

INSPECT = Path(__file__).resolve().parents[4] / 'references/plq110-direct/tools/ace6/mac/local/gpt_inspect.py'
APFS = Path(__file__).resolve().parents[3] / 'ios26-work/common-ace6/tools/apfs/apfs.py'
BLOCK = 4096
SAMPLE = 32


def require(ok, message):
    if not ok:
        raise ValueError(message)


def verify_data(blocks, manifest, data, part):
    require(data and data['mounted'] and not data['failure'] and data['initial_xid'] is not None,
            'missing Data mount or failed I/O')
    io = data['last_io']
    require(io and io['writes'] > 0 and io['flushes'] > 0 and not io['errors'], 'missing successful writes and sync')
    out = read_data_checkpoint(blocks, manifest, part)
    xid = out['committed_xid']
    require(data['uuid_crc32'] == out['uuid_crc32'] and xid > data['initial_xid'],
            'Data identity changed or checkpoint did not advance')
    if data.get('exit_io'):
        require(data['exit_io'] == {'flush': 0, 'xid': xid, 'restored': True},
                'UFS exit checkpoint or handback differs from Android readback')
    return {**data, **out}


def read_data_checkpoint(blocks, manifest, part):
    """Check the on-disk state independently of the success of the last boot."""
    apfs = runpy.run_path(str(APFS))
    header = blocks('sda17', 0, 1)
    uuid_crc = f'{zlib.crc32(header[72:88]):08x}'
    require(part['start_lba'] == manifest['data_start'] and part['bytes'] == manifest['data_blocks'] * BLOCK and
            apfs['checksum_ok'](header) and uuid_crc == manifest['data_uuid_crc32'] and
            struct.unpack_from('<4sIQ', header, 32) == (b'NXSB', BLOCK, manifest['data_blocks']),
            'Data identity or geometry mismatch')
    count, _, base = struct.unpack_from('<IIQ', header, 104)
    require(0 < count <= 1024 and base > 0 and base + count <= manifest['data_blocks'], 'unexpected Data ring')
    raw = blocks('sda17', base, count)
    ring = [raw[i:i + BLOCK] for i in range(0, len(raw), BLOCK)]
    checkpoints = []
    for block in ring:
        oid, xid, kind, _ = apfs['obj_hdr'](block)
        if (kind & apfs['OBJECT_TYPE_MASK'] == apfs['OBJECT_TYPE_NX_SUPERBLOCK'] and
                oid == apfs['OID_NX_SUPERBLOCK'] and block[32:36] == b'NXSB' and apfs['checksum_ok'](block)):
            checkpoints.append(xid)
    xid = apfs['obj_hdr'](header)[1]
    require(checkpoints and max(checkpoints) == xid and
            struct.unpack_from('<Q', header, 96)[0] == xid + 1, 'Data checkpoint not advanced or stale block zero')
    index, length = struct.unpack_from('<II', header, 136)
    require(index < count and 2 <= length <= count and ring[(index + length - 1) % count] == header,
            'inconsistent live Data checkpoint')
    for i in range(length - 1):
        block = ring[(index + i) % count]
        _, map_xid, kind, _ = apfs['obj_hdr'](block)
        require(apfs['checksum_ok'](block) and map_xid == xid and
                kind & apfs['OBJECT_TYPE_MASK'] == apfs['OBJECT_TYPE_CHECKPOINT_MAP'], 'bad Data checkpoint map')
    # Follow the committed object map through common's APFS reader. Read only
    # the blocks needed for the volume counters and init's marker lookup.
    def read_data(offset, size):
        require(offset >= 0 and size == BLOCK and offset % BLOCK == 0 and offset + size <= part['bytes'],
                'invalid Data metadata read')
        return blocks('sda17', offset // BLOCK, 1)

    reader = apfs['Blocks'](SimpleNamespace(read=read_data), BLOCK)
    omap = apfs['Omap'](reader, struct.unpack_from('<Q', header, 160)[0])
    oid = struct.unpack_from('<Q', header, 184)[0]
    address = omap.lookup(oid, xid)
    superblock = reader.get(address)
    require(superblock[32:36] == apfs['APFS_MAGIC'], 'Data volume superblock missing')
    volume = apfs['Volume'](SimpleNamespace(blocks=reader, block_size=BLOCK), 0, oid, address, superblock)
    require(volume.volname == 'Data' and volume.xid <= xid and volume.lookup('/.hakios-var-moved'),
            'Data marker missing from committed volume')
    return dict(uuid_crc32=uuid_crc, committed_xid=xid, valid_checkpoints=len(checkpoints), live_maps=length - 1,
                marker_on_disk=True, volume_allocated_bytes=volume.alloc_count * BLOCK, files=volume.num_files)


def verify(adb, serial, original, performance, manifest=None):
    def read(command, timeout=15):
        return subprocess.check_output([adb, '-s', serial, 'exec-out', f"su -c '{command}'"], timeout=timeout)

    def blocks(node, offset, length):
        data = read(f'dd if=/dev/block/{node} bs=4096 skip={offset} count={length} iflag=direct status=none')
        require(len(data) == length * BLOCK, f'incomplete read from {node}')
        return data

    ufs = performance.get('ufs') or {}
    require(ufs.get('gpt_verified') and ufs['used_entries'] == original['partitions_checked'],
            'missing or inconsistent XNU GPT scan')
    if manifest is None:
        require(ufs.get('read_test_complete') and ufs.get('restored') and not ufs['node_registered'],
                'need a complete read-test run including handback')
    else:
        require(manifest.get('ufs_mode') == 'root-ro' and ufs.get('node_registered')
                and ufs.get('root_switched') and ufs.get('boot_mount') == '/private/ramboot'
                and ufs.get('dyld_cache_read'), 'missing native UFS root switch or dyld cache')
        io = ufs.get('last_io')
        io_before_handback = None
        if ufs.get('data', {}).get('exit_io', {}).get('restored'):
            for line in ufs.get('lines', []):
                if line.startswith('ace6-ufs: Data exit '):
                    break
                match = re.fullmatch(
                    r'ace6-ufs: requests=(\d+) blocks=(\d+) bytes=(\d+) errors=(\d+)', line)
                if match:
                    io_before_handback = dict(zip(('requests', 'blocks', 'bytes', 'errors'),
                                                  map(int, match.groups())))
        checked_io = io_before_handback or io
        require(checked_io and checked_io['bytes'] > 0 and checked_io['errors'] == 0,
                'missing or failed UFS reads before controller handback')
    require(performance['android_slot'] == original['slot'] and original['model'] == 'PLQ110',
            'unexpected boot target')
    state = read('getprop ro.product.model; getprop sys.boot_completed; getprop ro.boot.slot_suffix')
    require(state.decode().split() == ['PLQ110', '1', original['slot']], 'Android boot not verified')
    sectors, block_bytes = map(int, read('cat /sys/block/sda/size /sys/block/sda/queue/logical_block_size').split())
    require(block_bytes == BLOCK and sectors * 512 == ufs['capacity_bytes'] and sectors % 8 == 0,
            'LUN 0 geometry mismatch')
    head = blocks('sda', 0, 6)
    tail = blocks('sda', sectors // 8 - 5, 5)
    hashes = [hashlib.sha256(x).hexdigest() for x in (head, tail)]
    require(hashes == original['current_gpt_sha256'], 'GPT differs from recorded post-resize layout')
    layout = runpy.run_path(str(INSPECT))['inspect'](head, tail)['partitions']
    require(set(layout) == set(ufs['partitions']), 'partition list differs')
    samples = {}
    for number, name in enumerate(('darwin', 'darwin_var', 'darwin_nvram'), 16):
        node = f'sda{number}'
        target = read(f'readlink -f /dev/block/by-name/{name}').decode().strip()
        require(target == '/dev/block/' + node, f'{name} node mismatch')
        offset, size = map(int, read(f'cat /sys/block/sda/{node}/start /sys/block/sda/{node}/size').split())
        part = layout[name]
        require(offset == part['start_lba'] * 8 and size * 512 == part['bytes'], f'{name} boundary mismatch')
        count = size // 8
        require(count >= 2 * SAMPLE, f'{name} too small')
        sample = dict(start=part['start_lba'], blocks=count, type_ok=True)
        if manifest is not None:
            require(sample == ufs['partitions'][name], f'{name} XNU geometry mismatch')
            continue
        sample['sample_blocks'] = SAMPLE
        for side, index in [('first', 0), ('last', count - SAMPLE)]:
            data = blocks(node, index, SAMPLE)
            require(data == blocks('sda', part['start_lba'] + index, SAMPLE), f'{name} mapping mismatch')
            sample[side] = f'{zlib.crc32(data):08x}'
        require(sample == ufs['partitions'][name], f'{name} XNU sample or geometry mismatch')
        samples[name] = sample
    if manifest is not None:
        data = None
        if manifest.get('data_mode') == 'apfs-rw':
            data = verify_data(blocks, manifest, ufs.get('data'), layout['darwin_var'])
        size = manifest['system_bytes']
        require(type(size) is int and 0 < size <= layout['darwin']['bytes']
                and size % BLOCK == 0 and size == ufs['system_bytes'],
                'unexpected System container size')
        header = blocks('sda16', 0, 1)
        require(header == blocks('sda', layout['darwin']['start_lba'], 1) and header[32:36] == b'NXSB'
                and f'{zlib.crc32(header):08x}' == ufs['header_crc32'] == manifest['system_header_crc32'],
                'System superblock mismatch')
        command = (f'dd if=/dev/block/sda16 bs=1048576 iflag=direct,count_bytes count={size} '
                   'status=none | sha256sum')
        digest = read(command, timeout=300).decode().split()[0]
        require(digest == manifest['system_sha256'], 'System readback SHA-256 mismatch')
        return dict(android_slot=original['slot'], gpt_sha256=hashes, system_sha256=digest,
                    checked_bytes=size, boot_mount=ufs['boot_mount'], root_switched=ufs['root_switched'],
                    dyld_cache_read=ufs['dyld_cache_read'], last_io=io,
                    io_before_handback=io_before_handback, data=data)
    return dict(android_slot=original['slot'], gpt_sha256=hashes, partitions=samples,
                checked_bytes=len(samples) * SAMPLE * BLOCK * 2, controller_restored=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--adb', default='adb')
    parser.add_argument('--serial', required=True)
    parser.add_argument('--root-manifest', type=Path, help='Verify a root-ro run and hash the System container')
    parser.add_argument('post_reboot', type=Path)
    parser.add_argument('run', type=Path)
    args = parser.parse_args()
    result = verify(args.adb, args.serial, json.loads(args.post_reboot.read_text(encoding='utf-8')),
                    json.loads((args.run / 'performance.json').read_text(encoding='utf-8')),
                    json.loads(args.root_manifest.read_text(encoding='utf-8')) if args.root_manifest else None)
    print(json.dumps(result, indent=2))
