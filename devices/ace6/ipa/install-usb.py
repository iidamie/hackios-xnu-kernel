#!/usr/bin/env python3
"""Deliver local IPAs to the K90 TrollStore watcher over Ace 6 runtime Fastboot."""

import argparse
import hashlib
from pathlib import Path
import plistlib
import re
import struct
import subprocess
import tempfile
import time
import zipfile
import zlib


SERIAL = 'ACE6XNU01'
HEADER = struct.Struct('<4sIQQ32s')
RAM_LIMIT = 64 << 10
RECORD_LIMIT = 2 << 20
FILE_LIMIT = 1 << 30
DARWIN_EBADMSG = 94


class RuntimeUSB:
    def __init__(self, fastboot, scratch):
        self.fastboot = fastboot
        self.packet = scratch / 'record.bin'
        self.log = scratch / 'console.txt'

    def command(self, *command, timeout=8):
        result = subprocess.run([self.fastboot, '-s', SERIAL, *map(str, command)],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors='replace', timeout=timeout)
        if result.returncode:
            raise RuntimeError(f'{" ".join(map(str, command))}: {result.stdout.strip()}')
        return result.stdout

    def getvar(self, name):
        result = self.command('getvar', name)
        match = re.search(rf'^{re.escape(name)}: ([^\r\n]+)', result, re.M)
        if not match:
            raise RuntimeError(f'fastboot did not report {name}: {result.strip()}')
        return match[1].strip()

    def wait_ready(self):
        if self.getvar('product') != 'ace6-xnu-usb' or int(self.getvar('max-download-size'), 16) != RECORD_LIMIT:
            raise RuntimeError('The connected Ace 6 boot lacks USB IPA support')
        for _ in range(100):
            if self.getvar('ipa-result') not in ('offline', 'busy'):
                return
            time.sleep(0.25)
        raise RuntimeError('The device did not start its USB IPA inbox')

    def send(self, data, digest, offset, size):
        record = HEADER.pack(b'IPA1', len(data), offset, size, digest) + data
        record = record.ljust(RAM_LIMIT + 1, b'\0')
        self.packet.write_bytes(record)
        crc = zlib.crc32(record)
        self.command('stage', self.packet, timeout=45)
        deadline = time.monotonic() + 45
        while time.monotonic() < deadline:
            status = self.getvar('ipa-result')
            if status == 'busy':
                time.sleep(0.05)
                continue
            match = re.fullmatch(r'([0-9a-f]{8}):(\d+)', status)
            if not match or int(match[1], 16) != crc:
                raise RuntimeError(f'USB IPA record at {offset} has an unexpected acknowledgement {status!r}')
            return int(match[2])
        raise RuntimeError(f'USB IPA record at {offset} timed out')

    def probe(self):
        # Exercise a maximum-size record and final rollback without publishing an archive.
        data = hashlib.shake_256(b'Ace 6 IPA USB probe').digest(RECORD_LIMIT - HEADER.size)
        total = len(data) + 1
        bad_digest = bytes(32)
        if self.send(data, bad_digest, 0, total) != 0:
            raise RuntimeError('USB IPA probe could not write a full record')
        if self.send(b'x', bad_digest, len(data), total) != DARWIN_EBADMSG:
            raise RuntimeError('USB IPA probe did not reject the invalid file SHA-256')
        print('USB IPA inbox verified: 2 MiB record and final SHA-256 rejection', flush=True)

    def tail(self):
        self.command('oem', 'log-tail')
        size = int(self.getvar('ram-bytes'), 16)
        crc = int(self.getvar('ram-crc32'), 16)
        self.command('get_staged', self.log)
        data = self.log.read_bytes()
        if len(data) != size or zlib.crc32(data) != crc:
            raise RuntimeError('Runtime console snapshot failed CRC verification')
        return data

    def install(self, path, bundle_id, timeout, evidence):
        with path.open('rb') as handle:
            size = path.stat().st_size
            if not 0 < size <= FILE_LIMIT:
                raise ValueError(f'{path.name}: IPA must be at most 1 GiB')
            digest = hashlib.file_digest(handle, 'sha256').digest()
            handle.seek(0)
            sent = progress = 0
            while sent < size:
                data = handle.read(min(RECORD_LIMIT - HEADER.size, size - sent))
                if not data:
                    raise RuntimeError(f'{path.name}: file shortened during USB transfer')
                result = self.send(data, digest, sent, size)
                if result:
                    raise RuntimeError(f'{path.name}: device rejected record at {sent} with Darwin errno {result}')
                sent += len(data)
                if sent >= progress or sent == size:
                    print(f'{bundle_id}: sent {sent:,}/{size:,} bytes', flush=True)
                    progress = sent + (32 << 20)

        print(f'{bundle_id}: SHA-256 verified on Ace 6. Waiting for TrollStore.', flush=True)
        archive_name = digest.hex().encode() + b'.ipa'
        status = re.compile(rb'trollstorehelper: (installed )?' + re.escape(archive_name) + rb'(?: failed)? \((\d+)\)')
        deadline = time.monotonic() + timeout
        log = b''
        last_error = None
        while time.monotonic() < deadline:
            try:
                log = self.tail()
            except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as error:
                last_error = error
                time.sleep(1)
                continue
            match = status.search(log)
            if match:
                if evidence:
                    (evidence / (digest.hex() + '.txt')).write_bytes(log)
                if not match[1]:
                    raise RuntimeError(f'{bundle_id}: K90 TrollStore returned {match[2].decode()}')
                print(f'{bundle_id}: K90 TrollStore installed (result {match[2].decode()})', flush=True)
                return
            time.sleep(1)
        if evidence:
            (evidence / (digest.hex() + '-timeout.txt')).write_bytes(log)
        message = f'{bundle_id}: no TrollStore result within {timeout} seconds'
        if last_error is not None:
            message += f' (last console error: {last_error})'
        raise RuntimeError(message)


def inspect_ipa(path):
    with zipfile.ZipFile(path) as archive:
        info = [item for item in archive.infolist()
                if re.fullmatch(r'Payload/[^/]+\.app/Info\.plist', item.filename)]
        if len(info) != 1 or info[0].file_size > 1 << 20:
            raise ValueError(f'{path.name}: expected one main application Info.plist')
        bundle = plistlib.loads(archive.read(info[0])).get('CFBundleIdentifier')
        if not isinstance(bundle, str) or not re.fullmatch(r'[A-Za-z0-9.-]+', bundle):
            raise ValueError(f'{path.name}: invalid bundle identifier')
        return bundle


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fastboot', default='fastboot', help='path to Android platform-tools fastboot')
    parser.add_argument('--probe', action='store_true', help='verify USB and UFS staging with a discarded test record')
    parser.add_argument('--hold-return', action='store_true', help='pause timed return after the optional probe')
    parser.add_argument('--timeout', type=int, default=600, help='seconds to wait for each installation result')
    parser.add_argument('--evidence', type=Path, help='save the device console when each installation finishes')
    parser.add_argument('ipa', type=Path, nargs='*')
    args = parser.parse_args()
    if not (args.probe or args.hold_return or args.ipa) or args.timeout <= 0:
        parser.error('Specify IPA files or a probe/hold action and a positive timeout')
    try:
        archives = [(path, inspect_ipa(path)) for path in args.ipa]
        if args.evidence:
            args.evidence.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='ace6-ipa-') as temporary:
            usb = RuntimeUSB(args.fastboot, Path(temporary))
            usb.wait_ready()
            if args.probe:
                usb.probe()
            if args.hold_return:
                usb.command('oem', 'hold-return')
                print('Timed return paused. USB stop and five-finger return remain available.', flush=True)
            for path, bundle_id in archives:
                usb.install(path, bundle_id, args.timeout, args.evidence)
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired, zipfile.BadZipFile) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
