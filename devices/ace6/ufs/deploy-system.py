#!/usr/bin/env python3
"""Replace only the recorded PLQ110 darwin System container from Android."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import socket
import struct
import subprocess

verify = runpy.run_path(str(Path(__file__).with_name('verify-reads.py')))
require = verify['require']
BLOCK = verify['BLOCK']
TRANSFER_BYTES = 256 << 20


def digest(data):
    return hashlib.sha256(data).hexdigest()


def image_identity(path):
    with path.open('rb') as fp:
        head = fp.read(BLOCK)
        magic, block_size, blocks = struct.unpack_from('<4sIQ', head, 32)
        size = path.stat().st_size
        require((magic, block_size, blocks * BLOCK) == (b'NXSB', BLOCK, size),
                f'{path} is not a complete 4 KiB APFS container')
        fp.seek(0)
        return dict(node='sda16', bytes_written=size, container_blocks=blocks,
                    sha256=hashlib.file_digest(fp, 'sha256').hexdigest(), superblock_sha256=digest(head))


def stream_segment(serial, command, fp, size):
    # Use the local adb server's binary shell protocol. Windows adb CLI
    # translates stdin as text, including treating 0x1a as end of file.
    frame = struct.Struct('<BI')
    with socket.create_connection(('127.0.0.1', 5037), timeout=90) as connection, \
            connection.makefile('rb') as wire:
        for service in (f'host:transport:{serial}', f'shell,v2,raw:{command}'):
            request = service.encode()
            connection.sendall(f'{len(request):04x}'.encode() + request)
            status = wire.read(4)
            if status == b'FAIL':
                raise ValueError(wire.read(int(wire.read(4), 16)).decode(errors='replace'))
            require(status == b'OKAY', f'adb rejected {service}')
        remaining = size
        while remaining:
            chunk = fp.read(min(65536, remaining))
            require(chunk, 'System input length changed during transfer')
            connection.sendall(frame.pack(0, len(chunk)) + chunk)
            remaining -= len(chunk)
        connection.sendall(frame.pack(4, 0))  # Close remote stdin and wait for dd's fsync and exit.
        while header := wire.read(frame.size):
            require(len(header) == frame.size, 'truncated adb shell frame')
            kind, length = frame.unpack(header)
            require(length <= 1 << 20, 'invalid adb shell frame length')
            payload = wire.read(length)
            require(len(payload) == length, 'incomplete adb shell output')
            if kind == 3:
                require(payload == b'\0', f'device write exited with {payload!r}')
                return
            if kind in (1, 2):
                print(payload.decode(errors='replace').strip(), flush=True)
        raise ValueError('adb shell closed before the write completed')


def deploy(args):
    state = args.deployment
    layout = json.loads((state / 'post-reboot.json').read_text())
    active = state / 'ufs-deployment-current.json'
    before = json.loads(active.read_text())
    old = image_identity(args.rollback)
    require(all(before['darwin'][key] == value for key, value in old.items()) and
            before['darwin']['direct_readback_verified'], 'rollback image differs from current receipt')
    report = json.loads((args.base / 'resource-audit.json').read_text())
    image = args.base / 'system-23g90.apfs'
    new = image_identity(image)
    require(report['build'] == '23G90' and not report['problems'] and report['new_resource_manifest_sha256']
            and (new['sha256'], new['bytes_written']) == (report['system_sha256'], report['system_bytes']),
            'candidate differs from the audited System')
    backup = state / f"ufs-deployment-{before['system_base']}.json"
    archived = state / f"ufs-deployment-{args.base.name}.json"
    require(not archived.exists(), 'this deployment has already been recorded')

    adb = [args.adb, '-s', args.serial]

    def remote(command, timeout=20):
        return subprocess.check_output(adb + ['exec-out', f"su -c '{command}'"], timeout=timeout)

    def read_blocks(node, index, count):
        data = remote(f'dd if=/dev/block/{node} bs={BLOCK} skip={index} count={count} iflag=direct status=none')
        require(len(data) == count * BLOCK, f'incomplete read from {node}')
        return data

    def check_target():
        props = remote('getprop ro.product.model; getprop sys.boot_completed; getprop ro.boot.slot_suffix')
        require(props.split() == [b'PLQ110', b'1', layout['slot'].encode()], 'Android device or slot mismatch')
        sectors, logical = map(int, remote('cat /sys/block/sda/size /sys/block/sda/queue/logical_block_size').split())
        require(logical == BLOCK and sectors % 8 == 0, 'LUN 0 geometry mismatch')
        head = read_blocks('sda', 0, 6)
        tail = read_blocks('sda', sectors // 8 - 5, 5)
        require([digest(head), digest(tail)] == layout['current_gpt_sha256'], 'unexpected GPT')
        table = runpy.run_path(str(verify['INSPECT']))['inspect'](head, tail)['partitions']
        require(table['darwin']['bytes'] == layout['partitions']['darwin']['bytes'], 'unexpected darwin GPT length')
        require(remote('readlink -f /dev/block/by-name/darwin').strip() == b'/dev/block/sda16', 'darwin node mismatch')
        start, count = map(int, remote('cat /sys/block/sda/sda16/start /sys/block/sda/sda16/size').split())
        require(start == table['darwin']['start_lba'] * 8 and count * 512 == table['darwin']['bytes']
                and 0 < new['bytes_written'] <= count * 512, 'invalid darwin geometry or System size')
        require(read_blocks('sda16', 0, 1) == read_blocks('sda', start // 8, 1), 'unexpected darwin mapping')

    def check_image(expected):
        size = expected['bytes_written']
        require(digest(read_blocks('sda16', 0, 1)) == expected['superblock_sha256'], 'darwin superblock differs')
        output = remote(f'dd if=/dev/block/sda16 bs=1048576 iflag=direct,count_bytes count={size} '
                        'status=none | sha256sum', timeout=600)
        require(output.split()[0].decode() == expected['sha256'], 'darwin full readback differs')

    def write_image(path, expected):
        size = expected['bytes_written']
        # Bound adb's queued data by waiting for the device to fsync each
        # segment before opening the next stream.
        with path.open('rb') as fp:
            for offset in range(0, size, TRANSFER_BYTES):
                count = min(TRANSFER_BYTES, size - offset)
                command = (f"su -c 'dd of=/dev/block/sda16 bs=1048576 iflag=count_bytes count={count} "
                           f"oflag=seek_bytes seek={offset} conv=nocreat,notrunc,fsync status=none'")
                stream_segment(args.serial, command, fp, count)
                if (offset + count) % (1 << 30) == 0 or offset + count == size:
                    print(f'Synced {offset + count} of {size} bytes to sda16', flush=True)
        check_target()
        check_image(expected)

    check_target()
    if args.restore_current:
        print('Restoring the System named by the active receipt', flush=True)
        write_image(args.rollback, old)
        print(f"sda16 full readback matched the active System {old['sha256']}", flush=True)
        return
    if args.resume:
        require(backup.is_file() and json.loads(backup.read_text()) == before,
                'resuming requires the pre-transfer receipt from an interrupted deployment')
    else:
        check_image(old)
    if not backup.exists():
        backup.write_text(active.read_text())
    print(f"Writing {new['bytes_written']} audited bytes to sda16", flush=True)
    try:
        write_image(image, new)
    except (OSError, ValueError, subprocess.SubprocessError):
        check_target()
        try:
            check_image(old)
        except ValueError:
            print('Restoring the previously verified System container', flush=True)
            write_image(args.rollback, old)
        raise
    receipt = dict(before, darwin=dict(new, direct_readback_verified=True),
                   system_base=args.base.name, previous_deployment=backup.name,
                   resource_manifest_sha256=report['new_resource_manifest_sha256'])
    encoded = json.dumps(receipt, indent=2) + '\n'
    archived.write_text(encoded)
    temporary = active.with_suffix('.json.new')
    temporary.write_text(encoded)
    temporary.replace(active)
    print(f"sda16 full readback matched {new['sha256']}", flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--adb', default='adb')
    parser.add_argument('--serial', required=True)
    parser.add_argument('--rollback', type=Path, required=True)
    recovery = parser.add_mutually_exclusive_group()
    recovery.add_argument('--restore-current', action='store_true', help='Replay the verified active System image')
    recovery.add_argument('--resume', action='store_true', help='Rewrite an interrupted deployment from byte zero')
    parser.add_argument('deployment', type=Path)
    parser.add_argument('base', type=Path)
    deploy(parser.parse_args())
